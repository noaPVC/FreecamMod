#include "freecam.h"
#ifdef FREECAM_DYNAMIC
#include "core/features/scenery_gate.h"
#include "hook/grid_stream.h"
#include "hook/scenery_draw.h"
#endif

#include <algorithm>
#include <functional>
#include <cstdint>
#include <vector>

#include "ModUtils.h"

#include "core/features/path_recorder.h"
#include "core/game_data_manager.h"
#include "gui/overlay.h"
#include "gui/capture/capture_panel.h"
#ifdef FREECAM_IGCS
#include "gui/connector/connector_link.h"
#endif
#include "hook/code_cave.h"
#include "hook/dx12hook.h"
#include "hook/shot_visibility.h"
#include "utils/time.h"
#include "utils/memory.h"
#include "utils/types.h"
#include "utils/debug.h"

Freecam::Freecam(HMODULE hModule) : hModule(hModule) {
    instance = this;
}

bool Freecam::Initialize() {
    if (!cfg.Initialize(hModule, actionMgr)) return false;
    cfg.Reload();
    freeCamera.OnConfigReload("startup");

    ModUtils::AttemptToGetWindowHandle();
    const HWND gameWindow = ModUtils::muWindow;
    if (!gameWindow) {
        LOG_ERROR("ui.start source=game stage=window outcome=missing");
        return false;
    }

    if (!GameDataManager::Init()) return false;
    freeCamera.Initialize(cfg.GetConfigDirPath());
    CaptureProjection::control.supported=Flight::DetectBuild()==Flight::Build::Ww2720;
#ifdef FREECAM_DYNAMIC
    SceneryGate::Configure(cfg.GetConfigDirPath());
#endif
    input.AttachFlightTrace(freeCamera.GetFlightTrace());
    if (!input.HookWndProc(gameWindow)) return false;

    if (!hookManager.Initialize()) return false;
    if (!hookManager.Hook(&GameDataManager::UpdateCameraMatrixFunc, &hkUpdateCameraMatrix, (void**)&origUpdateCameraMatrix))
        return false;
    if (!hookManager.Hook(&GetRawInputData, &Input::hkGetRawInputData, (void**)&Input::origGetRawInputData))
        return false;

    speedhack.Initialize(hookManager);
    if (!gui.RegisterHooks(hookManager)) return false;

    if (!hookManager.EnableAll()) return false;

    if (!hookManager.GetDaytimeUpdateCave().Hook(GameDataManager::DaytimeUpdateFunc.address)) return false;
    ShotVisibility::Attach(Flight::DetectBuild() == Flight::Build::Ww2720,
        uintptr_t(GetModuleHandleW(nullptr)), GameDataManager::WorldChrMan.address);

    Overlay::SetImGuiInitCallback([this]() { gui.Initialize(); });
    Overlay::SetRenderCallback([this]() { gui.Render(); });
    Overlay::InitializeOverlay(freeCamera.GetFlightTrace());
    // Publish the callbacks before any rendering thread can enter Present.
    if (!DX12Hook::Initialize(gameWindow))
        LOG_ERROR("ui.start source=game stage=hooks outcome=failed camera=available");

    cfg.AddReloadCallback([this](const char* source) { freeCamera.OnConfigReload(source); });
    cfg.AddReloadCallback([this](const char*) { this->OnConfigReload(); });

    return true;
}

void Freecam::Run() {
    if (!Initialize()) {
        LOG_ERROR("session.init outcome=failed");
        return;
    }

    auto nextDrain = std::chrono::steady_clock::now();
    while (isRunning) {
        CaptureSize::control.Pump();
        freeCamera.PumpOptionRetry();
        ShotVisibility::Pump();
        auto now = std::chrono::steady_clock::now();
        if (now >= nextDrain) {
            DX12Hook::CheckStartup();
#ifdef FREECAM_DYNAMIC
            SceneryGate::gate.Pump();
#ifdef FREECAM_GRID
            Grid::Pump();
#endif

#endif
            Logger::Drain();
            nextDrain = now + std::chrono::milliseconds(250);
        }
        auto& trace = freeCamera.GetFlightTrace();
        if (trace.ExportRequested()) trace.ExportPending(cfg.GetConfigDirPath());
        if (actionMgr.IsPressed(ActionType::ExitMod)) break;
        Sleep(10);
    }
}

void Freecam::OnConfigReload() {
    if (!freeCamera.IsEnabled()) {
        if (speedhack.IsFreecamOnly()) {
            speedhack.Disable();
        }

        auto& daytimeUpdateCave = hookManager.GetDaytimeUpdateCave();
        if (daytimeUpdateCave.IsFreecamOnly()) {
            daytimeUpdateCave.DisableCycleWeatherTime();
        }
    }
}

void Freecam::ToggleFreecam(GameData::GameRend* gameRend) {
    freeCamera.Toggle(gameRend);
    cfg.Reload("toggle");
}

void Freecam::ProcessInput(GameData::GameRend* gameRend, float deltaTime) {
	bool isDefaultSource = input.GetInputSource() == InputSource::Default;  // Prevent input from timeline window

    using enum ActionType;
    const float scrollDelta = input.GetScrollDelta();
    freeCamera.UpdateMovementLockKey(IsPressed(ToggleMovementLock), gui.IsEditing());

    if (const auto taps=input.TakeCameraToggles()) {
        const bool before=freeCamera.IsEnabled();
        if (taps&1u) ToggleFreecam(gameRend);
        LOG_INFO("camera.toggle source=key outcome=%s taps=%u enabled=%d",
            !(taps&1u)?"cancelled":before!=freeCamera.IsEnabled()?"applied":"unchanged",
            taps,int(freeCamera.IsEnabled()));
    }

    // TeleportToCamera
    if (IsJustPressed(TeleportToCamera)) {
        ToggleFreecam(gameRend);

        if (!freeCamera.IsEnabled()) {
            if (GameData::ChrIns* player = GameDataManager::GetPlayer()) {
                if (GameData::Camera* cam = gameRend->csDebugCam) {
                    player->chrModules->chrPhysics->localPos = cam->matrix.position();
                }
            }
        }
    }

    // Cycle weather time
    if (IsJustPressed(CycleWeatherTime)) {
        auto& daytimeUpdateCave = hookManager.GetDaytimeUpdateCave();
        bool isFreecamOnly = daytimeUpdateCave.IsFreecamOnly();
        if (!isFreecamOnly || (isFreecamOnly && freeCamera.IsEnabled())) {
            daytimeUpdateCave.ToggleCycleWeatherTime("key");
        } else LOG_INFO("lighting.cycle source=key outcome=ignored reason=freecam_off");
    }

    // Speedhack
    bool isSpeedhackFreecamOnly = speedhack.IsFreecamOnly();
    if (!isSpeedhackFreecamOnly || (isSpeedhackFreecamOnly && freeCamera.IsEnabled())) {
        if (IsJustPressed(ToggleSpeedhack)) speedhack.IsEnabled() ? speedhack.Disable() : speedhack.Enable();
        if (IsPressed(ScrollSpeedhackModifier) && speedhack.IsEnabled()) speedhack.AddSpeed(scrollDelta * 0.05f);
        if (IsJustPressed(ResetSpeedhackSpeed)) speedhack.SetSpeed(1.0);
    }

    // Free camera only
    if (!freeCamera.IsEnabled()) return;

    // FrameStepper
    if (IsPressed(StepFrames) || input.IsGamepadPressed(Pad::Action::Step)) {
        constexpr float holdWaitTime = 1.0f;
        if (frameStepperTimePressed <= 0 || frameStepperTimePressed >= holdWaitTime) {
            freeCamera.StepFrames();
        }
        frameStepperTimePressed += deltaTime;
    }
    else {
        frameStepperTimePressed = 0.0f;
    }

    freeCamera.SetMouseDelta(isDefaultSource ? input.GetMouseDelta() : 0);
    freeCamera.SetGamepadDelta(isDefaultSource ? input.GetThumbRight() : 0);

    freeCamera.SetIsSprinting(IsPressed(Sprint) || input.IsGamepadPressed(Pad::Action::Sprint));
    const bool resetY = input.IsGamepadJustPressed(Pad::Action::Reset);
    if (resetY) freeCamera.ResetCameraState(gameRend);
    if (IsJustPressed(ReloadConfig)) cfg.Reload("reload_key");

    if (input.IsGamepadJustPressed(Pad::Action::Weather)) {
        hookManager.GetDaytimeUpdateCave().ToggleCycleWeatherTime("gamepad");
    }

    if (IsJustPressed(StartEndRecording)) freeCamera.GetPathRecorder().Record("key");
    else if (input.IsGamepadJustPressed(Pad::Action::Record)) freeCamera.GetPathRecorder().Record("gamepad");
    if (IsJustPressed(StartEndPlayingRecording)) freeCamera.GetPathRecorder().PlayRecord("key");
    else if (input.IsGamepadJustPressed(Pad::Action::Replay)) freeCamera.GetPathRecorder().PlayRecord("gamepad");

    float3 velocity = 0;
    const bool tiltLeft = IsPressed(TiltLeft), tiltRight = IsPressed(TiltRight);
    const bool leftShoulder = input.IsGamepadPressed(Pad::Action::TiltLeft);
    const bool rightShoulder = input.IsGamepadPressed(Pad::Action::TiltRight);
    float rollVelocity = 0;
	float zoomVelocity = 0;
    if (isDefaultSource) {
        const float2 thumbLeft = input.GetThumbLeft();
        const float moveForward = IsPressed(MoveForward) - IsPressed(MoveBackward) + thumbLeft.y;
        const float moveRight   = IsPressed(MoveRight)   - IsPressed(MoveLeft)     + thumbLeft.x;
        const float moveUp      = IsPressed(MoveUp)      - IsPressed(MoveDown) 
                                + input.IsGamepadPressed(Pad::Action::Up)
                                - input.IsGamepadPressed(Pad::Action::Down);
		velocity = { moveRight, moveUp, moveForward };

        rollVelocity = tiltLeft - tiltRight + leftShoulder - rightShoulder;

        zoomVelocity = IsPressed(ZoomOut) - IsPressed(ZoomIn)
            + input.GetLeftTrigger() - input.GetRightTrigger() - IsPressed(ScrollZoomModifier) * scrollDelta;
    }

	freeCamera.AddVelocity(velocity);
    freeCamera.AddRollVelocity(rollVelocity, tiltLeft || tiltRight || leftShoulder || rightShoulder);
    freeCamera.AddZoomVelocity(zoomVelocity);
    
    if (IsPressed(ScrollCameraSpeedModifier)) freeCamera.AddSpeed(isDefaultSource ? scrollDelta : 0);

    // Number keys row
    if (input.IsPressed(VK_CONTROL)) {
        // Save states
        GameData::Camera* activeCamera = gameRend->GetActiveCamera();
        if (activeCamera) {
            for (int key = 0; key < 10; ++key) {
                int keyCode = key + (int)'0';

                if (input.IsJustPressed(keyCode)) {
                    freeCamera.GetCameraStateManager().SaveState(activeCamera, key, freeCamera.GetRotation());
                }
            }
        }
    }
    else {
        // Load states
        auto keysToProcess = input.GetReleasedNumkeys();
        if (!keysToProcess.empty()) {
            GameData::Camera* activeCamera = gameRend->GetActiveCamera();
            if (activeCamera) {
                freeCamera.GetCameraStateManager().StartLerpBetweenSlots(activeCamera, keysToProcess);
            }
        }
    }
    // Resolve ownership after this update's replay, tilt and slot commands.
    freeCamera.ApplyCommands(input.PollCameraCommands(), gameRend, timeline.IsPlaying(), resetY);
}
    
void Freecam::Update(GameData::GameRend* gameRend) {
    const auto began = FlightTrace::Clock::now();
    if (input.IsWindowJustGetFocused()) {
        cfg.Reload("focus");
    }

    float deltaTime = std::clamp(Time::DeltaTime(), 0.0f, 0.4f);
    freeCamera.LoadCameraState(gameRend);
    {
        input.UpdateGamepad();
        ProcessInput(gameRend, deltaTime);

        const bool timelinePlaying = freeCamera.IsEnabled() && timeline.Update(gameRend, deltaTime, GameDataManager::WorldChrMan.address);
        if (!freeCamera.IsEnabled()) timeline.Deactivate();
        const auto day = freeCamera.GetFlightTrace().IsCapturing()
            ? hookManager.GetDaytimeUpdateCave().ObserveDay() : Flight::Day{};
        freeCamera.Update(gameRend, deltaTime, timelinePlaying, nullptr, day);
        ShotVisibility::Camera(freeCamera.IsEnabled());

        if (!Overlay::IsInitialized()) input.Reset();
    }

    if (freeCamera.IsEnabled() || timing.updates) {
        const auto now = FlightTrace::Clock::now();
        if (!timing.updates) timing.start = began;
        const double ms = std::chrono::duration<double, std::milli>(now - began).count();
        ++timing.updates;
        timing.totalMs += ms;
        timing.maxMs = std::max(timing.maxMs, ms);
        timing.slow += ms >= 4;
        const double seconds = std::chrono::duration<double>(now - timing.start).count();
        if (seconds >= 10 || !freeCamera.IsEnabled()) {
            LOG_INFO("camera.timing updates=%zu wall_s=%.3f rate_hz=%.2f mean_ms=%.3f max_ms=%.3f over_4ms=%zu trace=%d",
                timing.updates, seconds, seconds > 0 ? timing.updates / seconds : 0,
                timing.totalMs / timing.updates, timing.maxMs, timing.slow, freeCamera.GetFlightTrace().IsCapturing());
            timing = {};
        }
    }
}

void __fastcall Freecam::hkUpdateCameraMatrix(GameData::GameRend* gameRend, void* rdx, void* r8, void* r9) {
    origUpdateCameraMatrix(gameRend, rdx, r8, r9);
    
    if (instance && gameRend) instance->Update(gameRend);
}

void Freecam::Dispose(bool processDetach) {
    LOG_INFO("Disposing Freecam...");
    isRunning = false;

    if (!processDetach) CaptureSize::control.Shutdown();
    Overlay::UninitializeOverlay(processDetach);
#ifdef FREECAM_IGCS
    if (!processDetach) CameraLink::link.Shutdown();
#endif
    DX12Hook::Uninitialize();

    freeCamera.DisableCamera();
    ShotVisibility::Detach(processDetach);
	speedhack.Disable();
    hookManager.Shutdown();
    input.UnhookWndProc(ModUtils::muWindow);
    if (!processDetach) freeCamera.FinishOptionRetry();
    Logger::Shutdown();

    instance = nullptr;
}
