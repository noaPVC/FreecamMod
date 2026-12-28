#pragma once
#include "utils/windows_lean.h"
#include <Xinput.h>
#include <cstdint>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include "core/input/action_type.h"
#include "core/input/gamepad.h"
#include <algorithm>

#include "core/config/con_var.h"
#include "utils/types.h"

#pragma comment(lib, "Xinput9_1_0.lib")

enum class InputSource {
    Default,
    Timeline,
};

class Action;
class FlightTrace;

class Input {
    struct KeyState {
        std::atomic<bool> down{}, pressed{}, released{};

        void Update(bool isDown) {
            if (isDown) {
                if (!down) pressed = true;
                down = true;
            }
            else {
                released = true;
                down = false;
            }
        }
    };

    ConVar<bool> disableController{ "input", "disable_controller", false };
    ConVar<bool> disableKeyboard{ "input", "disable_keyboard", false };
    ConVar<float> gamepadDeadzone{ "input", "gamepad_deadzone", 0.15f, 0.0f, 1.0f };
    ConVar<bool> swapSticks{"input","swap_sticks",false};
    ConVar<bool> swapTriggers{"input","swap_triggers",false};

public:
    static constexpr int NUM_KEYS_COUNT = 10;
    using ReleasedNumkeys = FixedVec<uint8_t, NUM_KEYS_COUNT>;

    Input();
    ~Input() { instance = nullptr; }

    static Input* GetInstance() { return instance; }

    bool HookWndProc(HWND hWnd);
    void UnhookWndProc(HWND hWnd);

    void Reset();
    void UpdateKey(int key, bool down, bool repeat = false);
    void SetWindowFocused(bool focused);

    // These discrete actions can arrive and finish between two camera updates.
    using Keys = FixedVec<int, 4>;
    using Commands = FixedVec<ActionType, 16>;
    void BindCommands(const Action& freeze, const Action& cycle, const Action& reset, const Action& roll,
                      const char* rollIssue, const char* cycleIssue, const Action* mark = nullptr,
                      const char* markIssue = nullptr, const Action* menu = nullptr, const Action* toggle = nullptr);
    unsigned TakeCameraToggles(uint64_t now = GetTickCount64());
    unsigned TakeMenuToggles() { return menuToggles.exchange(0); }
    void AttachFlightTrace(FlightTrace& trace) { flightTrace = &trace; }
    void SetCameraEnabled(bool enabled);
    void SetEditing(bool active);
    Commands PollCameraCommands();

    InputSource GetInputSource() const { return inputSource.load(); }
    void SetInputSource(InputSource source);
    static bool TimelineOwnsInput() {
        return instance && instance->GetInputSource() == InputSource::Timeline;
    }

    bool IsPressed(int vk) const { return keyStates[vk].down && !disableKeyboard; }
    bool IsJustPressed(int vk) const { return keyStates[vk].pressed && !disableKeyboard; }
    bool IsReleased(int vk) const { return keyStates[vk].released && !disableKeyboard; }

    bool IsHotkeyPressed(std::initializer_list<int> keys) const;

    float GetScrollDelta() const { return scrollDelta; }
    int2 GetMouseDelta() const { return mouseDelta; }

    bool IsWindowJustGetFocused() const { return isWindowJustFocused; }

    using getRawInputData_t = UINT(WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
    static inline getRawInputData_t origGetRawInputData{};
    static UINT WINAPI hkGetRawInputData(HRAWINPUT hRawInput, UINT uiCommand, LPVOID pData, PUINT pcbSize, UINT cbSizeHeader);

private:
    static inline Input* instance = nullptr;
    static inline LONG_PTR origWndProc = 0;

    bool isShouldGetInput = false;

    std::atomic<InputSource> inputSource{InputSource::Default};

    KeyState keyStates[256] = {};
    struct CommandBinding {
        Keys required, restricted;
        bool Matches(const Input& input, int trigger) const;
        bool Set(const Action& action);
    };
    CommandBinding freezeKey, cycleKey, rollKey, resetKey, markKey, menuKey, toggleKey;
    // The camera loop may run before or after Present clears transient input.
    std::atomic<unsigned> cameraToggles{};
    uint64_t toggleStamp{};
    void ClearCameraToggles(const char* reason);
    std::atomic<unsigned> menuToggles{};
    FlightTrace* flightTrace = nullptr;
    const char* markConflict = nullptr;
    const char* rollConflict = nullptr;
    const char* cycleConflict = nullptr;
    std::mutex commandMutex;
    Commands pending;
    unsigned droppedCommands = 0;
    std::atomic<bool> cameraEnabled{false}, editing{false};
    bool keyboardDisabled = false;
    void DiscardCommands(const char* reason);
    void CaptureCommand(ActionType type, const char* conflict = nullptr);
    float scrollDelta = 0.0f;
    int2 mouseDelta = 0;

    struct NumRowKey {
        bool wasRecentlyReleased = false;
        int pressId = 0;
    } numRowKeys[NUM_KEYS_COUNT]{};
    int id = 0;

    std::atomic<bool> isWindowFocused{true};
    std::atomic<bool> isWindowJustFocused{true};

    static LRESULT __stdcall hkWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

    std::atomic<uint64_t> padLayout{Pad::Layout{}.Pack()};
    std::atomic<bool> padReset{true};
    uint64_t currentPad{};
    WORD buttons{}, previousButtons{}, blocked{};
    bool present = false, neutralRequired = true;
    unsigned padTransitions = 0;
    std::chrono::steady_clock::time_point nextPadReport{};
    float2 thumbLeft{};
    float2 thumbRight{};
	float leftTrigger{};
	float rightTrigger{};

public:
    void BindGamepad(uint64_t layout) {
        if (padLayout.exchange(layout) != layout) padReset = true;
    }
    bool IsGamepadPressed(Pad::Action action) const { return (buttons & Pad::Mask(currentPad, action)) != 0; }
    bool IsGamepadJustPressed(Pad::Action action) const { return (buttons & ~previousButtons & Pad::Mask(currentPad,action)) != 0; }
    void SampleGamepad(const XINPUT_GAMEPAD* device);
    ConVar<float>& StickDeadzone() { return gamepadDeadzone; }
    ConVar<bool>& SwapSticks() { return swapSticks; }
    ConVar<bool>& SwapTriggers() { return swapTriggers; }
    ConVar<bool>& DisablePad() { return disableController; }
    ReleasedNumkeys GetReleasedNumkeys();
    float2 GetThumbLeft() const { return disableController ? float2() : thumbLeft; }
	float2 GetThumbRight() const { return disableController ? float2() : thumbRight; }
	float GetLeftTrigger() const { return disableController ? 0 : leftTrigger; }
	float GetRightTrigger() const { return disableController ? 0 : rightTrigger; }
    void UpdateGamepad();

private:
    void UpdateKeyboard(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

    bool IsCursorVisible();
};
