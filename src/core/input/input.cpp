#include "core/input/input.h"
#include "core/input/action_system.h"
#include "core/features/flight_trace.h"

#include <iostream>

#include "gui/overlay.h"
#include "utils/debug.h"
#include "utils/types.h"
#include "core/events.h"

#include "imgui_impl_win32.h"

Input::Input() {
    instance = this; 
}

void Input::SetInputSource(InputSource source) {
    if (inputSource.exchange(source) != source)
        LOG_INFO("input.owner source=menu owner=%s", source == InputSource::Timeline ? "timeline" : "camera");
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

LRESULT __stdcall Input::hkWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    if (Overlay::IsInitialized())
        ImGui_ImplWin32_WndProcHandler(hWnd, uMsg, wParam, lParam);

    if (instance) instance->UpdateKeyboard(hWnd, uMsg, wParam, lParam);

    return CallWindowProcW((WNDPROC)Input::origWndProc, hWnd, uMsg, wParam, lParam);
}

UINT WINAPI Input::hkGetRawInputData(HRAWINPUT hRawInput, UINT uiCommand, LPVOID pData, PUINT pcbSize, UINT cbSizeHeader) {
    UINT result = origGetRawInputData(hRawInput, uiCommand, pData, pcbSize, cbSizeHeader);

    if (result == (UINT)-1 || uiCommand != RID_INPUT || !pData)
        return result;

    RAWINPUT* raw = (RAWINPUT*)pData;

    if (raw->header.dwType == RIM_TYPEMOUSE) {
        // Disabling only mouse input for game and freecam when imgui window is hovered
        if (Overlay::IsInitialized() && ImGui::GetIO().WantCaptureMouse) {
            raw->data.mouse.usButtonFlags = 0;
            raw->data.mouse.lLastX = 0;
            raw->data.mouse.lLastY = 0;
        }
        else if (instance && instance->isShouldGetInput) {
            instance->mouseDelta.x += raw->data.mouse.lLastX;
            instance->mouseDelta.y += raw->data.mouse.lLastY;
        }
    }

    return result;
}

bool Input::HookWndProc(HWND hWnd) {
    LOG_INFO("Hooking WndProc...");
    if (!hWnd) {
        LOG_ERROR("Failed to hook WndProc: Invalid window handle %p", hWnd);
        return false;
    }

    origWndProc = SetWindowLongPtr(hWnd, GWLP_WNDPROC, (LONG_PTR)Input::hkWndProc);
    return true;
}

void Input::UnhookWndProc(HWND hWnd) {
    LOG_INFO("Unhooking WndProc...");
    if (!origWndProc || !hWnd) {
        LOG_WARN("Failed to unhook WndProc: No original WndProc or invalid window handle");
        return;
    }

    SetWindowLongPtrW(hWnd, GWLP_WNDPROC, origWndProc);
}

void Input::UpdateGamepad() {
    XINPUT_STATE current{};
    SampleGamepad(XInputGetState(0, &current) == ERROR_SUCCESS ? &current.Gamepad : nullptr);
}

void Input::SampleGamepad(const XINPUT_GAMEPAD* device) {
    previousButtons = buttons;
    buttons = 0;
    thumbLeft = thumbRight = 0;
    leftTrigger = rightTrigger = 0;
    if (present != bool(device)) {
        present = device != nullptr;
        padReset = true;
        const auto now = std::chrono::steady_clock::now();
        if (now >= nextPadReport) {
            LOG_INFO("gamepad.connection source=xinput connected=%d suppressed=%u", present, padTransitions);
            padTransitions = 0;
            nextPadReport = now + std::chrono::seconds(1);
        } else ++padTransitions;
    }
    if (!device || !cameraEnabled || !isWindowFocused || editing || disableController) {
        padReset = true;
        return;
    }
    const auto layout = padLayout.load();
    if (padReset.exchange(false) || layout != currentPad) {
        currentPad = layout;
        blocked = device->wButtons;
        neutralRequired = true;
        previousButtons = 0;
    }
    blocked &= device->wButtons;
    buttons = device->wButtons & ~blocked;
    const float deadzone = gamepadDeadzone;
    auto stick = [&](SHORT x, SHORT y) -> float2 {
        float2 v = float2(x,y) / 32767.f;
        const float length = v.length();
        if (length <= deadzone || deadzone >= 1) return {};
        return v * ((std::min(length,1.f) - deadzone) / (length * (1.f-deadzone)));
    };
    float2 move = stick(device->sThumbLX,device->sThumbLY);
    float2 look = stick(device->sThumbRX,device->sThumbRY);
    if (swapSticks) std::swap(move,look);
    const auto left = device->bLeftTrigger, right = device->bRightTrigger;
    if (neutralRequired) {
        if (move.lengthSquared() || look.lengthSquared() || left || right) return;
        neutralRequired = false;
    }
    thumbLeft = move;
    thumbRight = {look.x,-look.y};
    leftTrigger = left / 255.f;
    rightTrigger = right / 255.f;
    if (swapTriggers) std::swap(leftTrigger,rightTrigger);
}

void Input::UpdateKeyboard(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    int key = -1;
    switch (uMsg) {
        case WM_KILLFOCUS:
        case WM_SETFOCUS:
        case WM_ACTIVATEAPP:
            SetWindowFocused(uMsg == WM_SETFOCUS || (uMsg == WM_ACTIVATEAPP && wParam != 0));
            return;

        case WM_SETCURSOR:
            isShouldGetInput = !IsCursorVisible() && isWindowFocused;
            break;

        case WM_DPICHANGED:
            EventBus::Emit(Event::DPIChanged{});
            break;

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYUP:
            key = (int)wParam;
            break;

        case WM_LBUTTONDOWN: case WM_LBUTTONUP: key = VK_LBUTTON; break;
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: key = VK_RBUTTON; break;
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: key = VK_MBUTTON; break;
        case WM_XBUTTONDOWN: case WM_XBUTTONUP:
            key = (HIWORD(wParam) == XBUTTON1) ? VK_XBUTTON1 : VK_XBUTTON2;
            break;

        case WM_MOUSEWHEEL:
            scrollDelta += (float)GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
            return;
    }

    if (key == -1 || key >= 256) return;

    bool isDown = (uMsg == WM_KEYDOWN || uMsg == WM_SYSKEYDOWN ||
        uMsg == WM_LBUTTONDOWN || uMsg == WM_RBUTTONDOWN ||
        uMsg == WM_MBUTTONDOWN || uMsg == WM_XBUTTONDOWN);

    const bool repeat = (uMsg == WM_KEYDOWN || uMsg == WM_SYSKEYDOWN) && (lParam & (1LL << 30));
    UpdateKey(key, isDown, repeat);
}

namespace {
void IgnoreCommand(ActionType type, const char* reason) {
    const char* event = type == ActionType::ResetRoll ? "roll.reset" :
        type == ActionType::ToggleFreeze ? "freeze.request" :
        type == ActionType::CycleFreezeTarget ? "freeze.cycle" :
        type == ActionType::MarkVisibility ? "trace.mark" : "camera.reset";
    LOG_INFO("%s source=key outcome=ignored reason=%s", event, reason);
}
}

void Input::DiscardCommands(const char* reason) {
    for (auto type : pending) IgnoreCommand(type, reason);
    pending.clear();
}

bool Input::CommandBinding::Set(const Action& action) {
    if (std::ranges::equal(required, action.GetRequiredKeys()) &&
        std::ranges::equal(restricted, action.GetRestrictedKeys())) return false;
    required = action.GetRequiredKeys();
    restricted = action.GetRestrictedKeys();
    return true;
}

void Input::BindCommands(const Action& freeze, const Action& cycle, const Action& reset, const Action& roll,
                         const char* rollIssue, const char* cycleIssue, const Action* mark, const char* markIssue,
                         const Action* menu, const Action* toggle) {
    std::lock_guard guard(commandMutex);
    if (keyboardDisabled != disableKeyboard) {
        keyboardDisabled = disableKeyboard;
        menuToggles = 0;
        ClearCameraToggles("keyboard_changed");
        DiscardCommands("keyboard_disabled");
    }
    bool changed = freezeKey.Set(freeze);
    changed |= cycleKey.Set(cycle);
    changed |= resetKey.Set(reset);
    changed |= rollKey.Set(roll);
    if (changed || rollConflict != rollIssue || cycleConflict != cycleIssue) DiscardCommands("rebind");
    rollConflict = rollIssue;
    cycleConflict = cycleIssue;
    if (mark) markKey.Set(*mark);
    else markKey = {};
    markConflict = markIssue;
    if (!toggle || toggleKey.Set(*toggle)) {
        if (!toggle) toggleKey={};
        ClearCameraToggles("rebind");
    }
    if (!menu || menuKey.Set(*menu)) {
        if (!menu) menuKey = {};
        menuToggles = 0;
    }
}

void Input::SetCameraEnabled(bool enabled) {
    std::lock_guard guard(commandMutex);
    if (cameraEnabled.exchange(enabled) != enabled) {
        padReset = true;
        ClearCameraToggles("camera_changed");
    }
    if (!enabled) DiscardCommands("freecam_off");
}

void Input::SetEditing(bool active) {
    std::lock_guard guard(commandMutex);
    if (editing.exchange(active) != active) padReset = true;
    if (active) {
        ClearCameraToggles("editing");
        DiscardCommands("editing");
    }
}

bool Input::CommandBinding::Matches(const Input& input, int trigger) const {
    if (std::find(required.begin(), required.end(), trigger) == required.end()) return false;
    for (int key : required) {
        if (key <= 0 || key >= 256 || !input.keyStates[key].down) return false;
        // Never reinterpret a held trigger on a modifier transition.
        if (Action::IsModifier(trigger) && !Action::IsModifier(key)) return false;
    }
    for (int key : restricted)
        if (key <= 0 || key >= 256 || input.keyStates[key].down) return false;
    return true;
}

void Input::CaptureCommand(ActionType type, const char* conflict) {
    if (keyboardDisabled) return IgnoreCommand(type, "keyboard_disabled");
    if (editing) return IgnoreCommand(type, "editing");
    if (!cameraEnabled) return IgnoreCommand(type, "freecam_off");
    if (conflict) {
        LOG_WARN("%s source=key outcome=ignored reason=conflict action=%s",
            type == ActionType::ResetRoll ? "roll.reset" : type == ActionType::MarkVisibility ? "trace.mark" : "freeze.cycle", conflict);
        return;
    }
    if (type == ActionType::MarkVisibility) {
        // Mark the most recently completed sample even if the camera update has stalled.
        if (flightTrace) flightTrace->Mark();
        else IgnoreCommand(type, "unavailable");
        return;
    }
    if (!pending.try_push_back(type)) ++droppedCommands;
}

void Input::UpdateKey(int key, bool down, bool repeat) {
    if (key <= 0 || key >= 256) return;
    std::lock_guard guard(commandMutex);
    if (!isWindowFocused) return;
    auto& state = keyStates[key];
    const bool edge = down && !state.down && !repeat;
    state.Update(down);
    if (!edge) return;

    // The menu works with the camera off. Keep taps across frame resets and
    // key-up, even if Present arrives after the whole key press.
    if (menuKey.Matches(*this, key)) {
        if (keyboardDisabled) LOG_INFO("ui.menu source=shortcut outcome=ignored reason=keyboard_disabled");
        else ++menuToggles;
    }
    if (toggleKey.Matches(*this,key)) {
        if (keyboardDisabled || editing)
            LOG_INFO("camera.toggle source=key outcome=ignored reason=%s",keyboardDisabled?"keyboard_disabled":"editing");
        else {
            const auto now=GetTickCount64();
            if (cameraToggles && now-toggleStamp>750) ClearCameraToggles("expired");
            toggleStamp=now;
            ++cameraToggles;
        }
    }
    if (markKey.Matches(*this, key)) CaptureCommand(ActionType::MarkVisibility, markConflict);
    const bool cycle = cycleKey.Matches(*this, key);
    if (cycle) CaptureCommand(ActionType::CycleFreezeTarget, cycleConflict);
    if ((!cycle || cycleConflict) && freezeKey.Matches(*this, key)) CaptureCommand(ActionType::ToggleFreeze);
    // A conflicting roll chord must never fall through to full reset.
    if (rollKey.Matches(*this, key)) CaptureCommand(ActionType::ResetRoll, rollConflict);
    else if (resetKey.Matches(*this, key)) CaptureCommand(ActionType::ResetSettings);
}

void Input::ClearCameraToggles(const char* reason) {
    if (const auto taps=cameraToggles.exchange(0))
        LOG_INFO("camera.toggle source=key outcome=discarded reason=%s taps=%u",reason,taps);
}

unsigned Input::TakeCameraToggles(uint64_t now) {
    if (!cameraToggles) return 0;
    std::unique_lock guard(commandMutex,std::try_to_lock);
    if (!guard || now<toggleStamp) return 0;
    // Do not activate a stale shortcut after loading or a long stall.
    if (now-toggleStamp>750) ClearCameraToggles("expired");
    return cameraToggles.exchange(0);
}

Input::Commands Input::PollCameraCommands() {
    std::unique_lock guard(commandMutex, std::try_to_lock);
    if (!guard) return {};
    if (droppedCommands) {
        LOG_WARN("input.commands source=key capacity=%zu dropped=%u", pending.capacity(), droppedCommands);
        droppedCommands = 0;
    }
    const auto commands = pending;
    pending.clear();
    return commands;
}

void Input::SetWindowFocused(bool focused) {
    std::lock_guard guard(commandMutex);
    if (focused && !isWindowFocused) isWindowJustFocused = true;
    if (isWindowFocused.exchange(focused) != focused) padReset = true;
    isShouldGetInput = focused && !IsCursorVisible();
    if (!focused) {
        if (const auto count = menuToggles.exchange(0))
            LOG_INFO("ui.menu source=focus outcome=discarded taps=%u", count);
        ClearCameraToggles("focus_lost");
        DiscardCommands("focus_lost");
        Reset();
        for (KeyState& key : keyStates) key.down = false;
    }
}

bool Input::IsCursorVisible() {
    CURSORINFO ci = {};
    ci.cbSize = sizeof(ci);
    return GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING);
}

void Input::Reset() {
    for (KeyState& key : keyStates) {
        key.pressed.store(false, std::memory_order_relaxed);
        key.released.store(false, std::memory_order_relaxed);
    }
    scrollDelta = 0.0f;
    mouseDelta = 0;
    isWindowJustFocused = false;
}

bool Input::IsHotkeyPressed(std::initializer_list<int> keys) const {
    bool allPressed = true;
    bool anyJustPressed = false;
    for (int k : keys) {
        if (!IsPressed(k)) { allPressed = false; break; }
        if (IsJustPressed(k)) anyJustPressed = true;
    }
    return allPressed && anyJustPressed;
}

Input::ReleasedNumkeys Input::GetReleasedNumkeys() {
    bool isAnyPressed = false;
    for (int key = 0; key < NUM_KEYS_COUNT; ++key) {
        int keyCode = key + (int)'0';

        if (IsReleased(keyCode)) {
            numRowKeys[key].wasRecentlyReleased = true;
        }

        if (IsPressed(keyCode)) {
            isAnyPressed = true;
            numRowKeys[key].wasRecentlyReleased = false;

            if (IsJustPressed(keyCode)) {
                numRowKeys[key].pressId = ++id;
                EventBus::Emit(Event::StateQueued{ .slot = key });   // probably not the best place to do that
            }
        }
    }

    if (isAnyPressed || id == 0) return {};

    ReleasedNumkeys result{};
    for (int key = 0; key < NUM_KEYS_COUNT; ++key) {
        if (numRowKeys[key].wasRecentlyReleased) {
            numRowKeys[key].wasRecentlyReleased = false;
            result.push_back(key);
        }
    }

    if (!result.empty()) {
        std::sort(result.begin(), result.end(), [this](uint8_t a, uint8_t b) {
                return numRowKeys[a].pressId < numRowKeys[b].pressId;
            }
        );
    }

    id = 0;

    return result;
}
