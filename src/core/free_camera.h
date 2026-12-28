#pragma once
#include "core/config/con_var.h" 
#include "core/features/frame_stepper.h"
#include "core/features/flight_trace.h"
#include "core/features/game_state_manager.h"
#include "core/features/path_recorder.h"
#include "core/features/shot_motion.h"
#include "core/features/camera_state_manager.h"
#include "core/game_data/game_data.h"
#include "utils/types.h"

class FreeCamera {
    ConVar<bool>  freezeGame             { "freecam", "freeze_game",                  true  };
    ConVar<bool>  freezeEntities         { "freecam", "freeze_entities",              true  };
    ConVar<bool>  freezePlayer           { "freecam", "freeze_player",                true  };
    ConVar<bool>  disablePlayerControls  { "freecam", "disable_player_controls",      true  };
    ConVar<bool>  resetCameraState       { "freecam", "reset_camera_state",           true  };

    ConVar<bool>  hideHud                { "game_options", "hide_hud",                true  };
    ConVar<bool>  disableAntiAliasing    { "game_options", "disable_anti_aliasing",   false };
    ConVar<bool>  disableMotionBlur      { "game_options", "disable_motion_blur",     false };
    ConVar<bool>  removeVignette         { "game_options", "remove_vignette",         false };
    ConVar<bool>  removeChromaticAberration { "game_options", "remove_chromatic_aberration", false };

    ConVar<float> sensitivity            { "camera_settings", "sensitivity",          1.0f  };
    ConVar<float> defaultSpeed           { "camera_settings", "default_speed",        10.0f, 0.0f };
    ConVar<float> tiltSpeed              { "camera_settings", "tilt_speed",           0.5f,  0.0f };
    ConVar<float> speedMult              { "camera_settings", "speed_multiplier",     2.5f,  0.0f };
    ConVar<float> zoomSpeed              { "camera_settings", "zoom_speed",           0.7f,  0.0f };

    ConVar<float> minFov                 { "camera_settings", "min_fov",              0.000087f, MIN_FOV, MAX_FOV };
    ConVar<float> maxFov                 { "camera_settings", "max_fov",              2.70f,     MIN_FOV, MAX_FOV };
    ConVar<float> pitchLimit             { "camera_settings", "pitch_limit",          1.55f };

    ConVar<bool>  invert_camera_x        { "camera_settings", "invert_camera_x",      false };
    ConVar<bool>  invert_camera_y        { "camera_settings", "invert_camera_y",      false };

    ConVar<bool>  smoothCameraMovement   { "smooth_camera_settings", "smooth_camera_movement", true  };
    ConVar<bool>  smoothCameraRotation   { "smooth_camera_settings", "smooth_camera_rotation", false };
    ConVar<float> smoothSensitivity      { "smooth_camera_settings", "sensitivity",            1.0f  };
    ConVar<float> smoothTiltSpeed        { "smooth_camera_settings", "tilt_speed",             0.05f };
    ConVar<bool> smoothCameraZoom{"smooth_camera_settings","smooth_camera_zoom",true};
    ConVar<float> movementDamping{"smooth_camera_settings","movement_damping",14.f,0.1f,60.f};
    ConVar<float> rotationDamping{"smooth_camera_settings","rotation_damping",1.f,0.1f,60.f};
    ConVar<float> zoomDamping{"smooth_camera_settings","zoom_damping",16.f,0.1f,60.f};

public:
    struct ShakeOptions {
        ConVar<bool> enabled;
        ConVar<float> centimetres, degrees, hz;
        ConVar<int> seed;
        explicit ShakeOptions(bool timeline) :
            enabled("camera_shake", timeline ? "timeline_enabled" : "manual_enabled", false),
            centimetres("camera_shake", timeline ? "timeline_cm" : "manual_cm", .6f, 0.f, 100.f),
            degrees("camera_shake", timeline ? "timeline_degrees" : "manual_degrees", .08f, 0.f, 15.f),
            hz("camera_shake", timeline ? "timeline_hz" : "manual_hz", 1.4f, .05f, 30.f),
            seed("camera_shake", timeline ? "timeline_seed" : "manual_seed", 1, 0, 1000000) {}
        ShotMotion::Shake Settings() const { return {centimetres, degrees, hz, unsigned(int(seed))}; }
    };
    ShakeOptions manualShake{false}, timelineShake{true};
    void SetTimelineSampleTime(float seconds) { timelineSeconds = seconds; }
    void SetTraceTiming(Flight::Timing timing) { traceTiming = timing; }
    void RequestClearMotion() { clearRequested = true; }
    struct Damping { const char* label; ConVar<bool>& enabled; ConVar<float>& rate; };
    std::array<Damping,3> DampingControls() {
        return {{{"Movement", smoothCameraMovement, movementDamping}, {"Rotation", smoothCameraRotation, rotationDamping},
                 {"Zoom", smoothCameraZoom, zoomDamping}}};
    }
    struct FreezeStatus {
        bool game, player, entities, requested;
        const char* Target() const {
            if (game) return "game";
            if (player && entities) return "player + enemies & NPCs";
            if (player) return "player";
            return entities ? "enemies & NPCs" : "none";
        }
        bool HasTarget() const { return game || player || entities; }
        bool HasRequest() const { return requested && HasTarget(); }
    };
    struct alignas(8) FreezeNotice {
        FreezeStatus state{};
        bool pending = false, cycle = false;
    };

    FreeCamera() {}

    void Initialize(const std::filesystem::path& directory) {
        gameStateManager.InitializeOptions(directory);
        flightTrace.LoadScenery(directory / "scenery.txt");
    }
    void PumpOptionRetry() { gameStateManager.PumpOptionRetry(); }
    void FinishOptionRetry() { gameStateManager.FinishOptionRetry(); }

    void OnConfigReload(const char* source = "config");
    void Update(GameData::GameRend* gameRend, float deltaTime,
                bool timelinePlaying = false, const GameData::ChrIns* player = nullptr, Flight::Day day = {});

    void Toggle();
    void Toggle(GameData::GameRend* rend);
    void DisableCamera();

    FreezeStatus GetFreezeStatus() const { return freezeStatus.load(); }
    FreezeNotice TakeFreezeNotice() { return freezeNotice.exchange({}); }
    void ToggleFreeze();
    void CycleFreezeTarget();
    void ResetCameraState(GameData::GameRend* gameRend);
    void ApplyCommands(const Input::Commands& commands, GameData::GameRend* rend, bool timelinePlaying, bool resetY);
    bool ResetRoll(GameData::GameRend* rend, bool timelinePlaying, bool fullReset = false);

    void SetMouseDelta(int2 delta) { mouseDelta = delta; }
    void SetGamepadDelta(float2 delta) { gamepadDelta = delta; }
    void SetIsSprinting(bool enabled) { isSprinting = enabled; }
    void SetRotation(EulerAngles value) { rotation = value; rotationEdited = true; }
    // Timeline lenses and rotations may exceed the manual zoom and pitch limits.
    // Keep the exact basis at a pole until the next intentional manual input.
    void SetTimelineFov(GameData::Camera& camera, float radians) {
        camera.fov = radians;
        holdFov = true;
    }
    void SetTimelineRotation(GameData::Camera& camera, Quaternion q) {
        const auto m = Quaternion(q.normalized()).toRotationMatrix();
        camera.matrix.c0 = {m.c0.x, m.c1.x, m.c2.x, 0};
        camera.matrix.c1 = {m.c0.y, m.c1.y, m.c2.y, 0};
        camera.matrix.c2 = {m.c0.z, m.c1.z, m.c2.z, 0};
        rotation = camera.GetEuler();
        rotationEdited = false;
        holdRotation = true;
    }

    bool IsMovementLocked() const { return lockRequested.load(); }
    void SetMovementLocked(bool locked, const char* source = "api") {
        if (!isEnabled) return;
        if (lockRequested.exchange(locked) != locked)
            LOG_INFO("lock.request source=%s enabled=%d", source, locked);
    }
    void UpdateMovementLockKey(bool down, bool editing) {
        if (down && !lockKeyDown && !editing) SetMovementLocked(!IsMovementLocked(), "key");
        lockKeyDown = down;
    }
    FlightTrace& GetFlightTrace() { return flightTrace; }

    void AddSpeed(float deltaSpeed) {
        if (!IsMovementLocked() && !wasLocked) SetSpeed(speed + deltaSpeed * (0.05f * speed + 0.01f));
    }
    void AddVelocity(const float3& deltaVel) { velocity += deltaVel; }
    void AddRollVelocity(float deltaRoll, bool held = false) {
        tiltHeld = held || deltaRoll != 0;
        if (!tiltHeld) suppressTilt = false;
        if (!suppressTilt) rollVelocity += deltaRoll;
    }
    void AddZoomVelocity(float deltaZoom) { zoomVelocity += deltaZoom; }
    void AddFov(GameData::Camera* cam, float deltaFov) { SetFov(cam, cam->fov + deltaFov); }

    bool IsEnabled() const { return isEnabled; }
    const EulerAngles GetRotation() const { return rotation; }

    constexpr float GetMinFov() const { return MIN_FOV; }
    constexpr float GetMaxFov() const { return MAX_FOV; }
    float GetSpeed() const { return speed; }
    void SetSpeed(float newSpeed) { speed = std::max<float>(newSpeed, 0.0f); }

    GameData::Camera* GetCameraState() { return m_gameRend ? &savedCameraState : nullptr; }
    FrameStepper& GetFrameStepper() { return frameStepper; }
    PathRecorder& GetPathRecorder() { return pathRecorder; }
    CameraStateManager& GetCameraStateManager() { return cameraStateManager; }
    void StepFrames() { std::lock_guard lock(freezeMutex); frameStepper.StepFrames(); }
    void CancelSteps() { std::lock_guard lock(freezeMutex); frameStepper.Reset(); }

    void SaveCameraState(GameData::GameRend* gameRend) {
        auto* freeCamera = gameRend->csDebugCam;
        if (isEnabled && freeCamera) {
            savedCameraState = *freeCamera;
        }
    }

    void LoadCameraState(GameData::GameRend* gameRend) {
        auto* freeCamera = gameRend->csDebugCam;
        if (isEnabled && freeCamera) {
            *freeCamera = savedCameraState;
            displayedShake = displayedProjection = false;
        }
    }

private:
    std::atomic<bool> clearRequested{false};
    bool displayedShake = false;
    bool displayedProjection = false;
    double manualSeconds = 0;
    float timelineSeconds = 0;
    Flight::Timing traceTiming{};
    int motionMode = 0;
    unsigned motionFrames = 0, invalidMotion = 0;
    void FinishShot(GameData::GameRend* rend, float dt, bool timeline, bool playback);
    void ChangeMotion(int mode, const char* reason);
    std::atomic<bool> isEnabled{false};
    std::atomic<bool> lockRequested{false};
    bool lockKeyDown = false;
    bool wasLocked = false;
    bool rotationEdited = false;
    bool holdRotation = false;
    bool holdFov = false;
    bool isFirstEnable = true;
    bool isSprinting = false;
    bool tiltHeld = false;
    bool suppressTilt = false;
    std::mutex freezeMutex;
    std::atomic<FreezeStatus> freezeStatus{FreezeStatus{true, true, true, false}};
    std::atomic<FreezeNotice> freezeNotice{};
    FreezeStatus configuredFreeze{};
    FlightTrace::Clock::time_point nextMenuFreezeLog{};
    unsigned suppressedReloads = 0;

    GameStateManager gameStateManager{};
    FrameStepper frameStepper{ gameStateManager };
    PathRecorder pathRecorder{};
    CameraStateManager cameraStateManager{};
    FlightTrace flightTrace{};

    GameData::GameRend* m_gameRend{};
    GameData::Camera savedCameraState{};

    float speed = 10.0f;
    float3 velocity = float3(0);
    float zoomVelocity = 0.0f;
    float2 yawPitchVelocity = 0;
    float rollVelocity = 0.0f;

    int2 mouseDelta = 0;
    float2 gamepadDelta = 0;

    EulerAngles rotation{};

    static constexpr float MIN_FOV = 0.000126f;
    static constexpr float MAX_FOV = 3.13f;

    void EnableCamera(GameData::GameRend* rend);
    void DisableCamera(GameData::GameRend* rend);

    void UpdatePosition(GameData::Camera* camera, float dt);
    void ClearMotion();
    void WriteRotation(GameData::Camera* camera);
    void ReadHeldRotation(const GameData::Camera& camera);
    void UpdateRotation(GameData::Camera* freeCamera, float dt);
    void UpdateFov(GameData::Camera* camera, float dt);
    void UpdateVelocity(float dt);
    void UpdateZoomVelocity(float dt);

    FreezeStatus ConfiguredFreeze() const;
    void ReloadFreeze(const char* source);
    void ApplyFreezeState(FreezeStatus state, const char* source, const char* reason);
    void LogFreeze(const char* source, const char* reason, FreezeStatus previous, unsigned suppressed) const;
    void ApplyGameOptions(bool enabled);
    void ResetCameraState(GameData::Camera* freeCamera, GameData::Camera* playerCamera, const char* source);

    void CopyPositionAndFov(GameData::Camera* toCamera, GameData::Camera* fromCamera);
    void CopyRotation(GameData::Camera* toCamera, GameData::Camera* fromCamera);
    float ComputeZoomFactor(float fov);

    void SetFov(GameData::Camera* cam, float newFov) { cam->fov = std::clamp<float>(newFov, minFov, maxFov); }

    struct RotationCache {
        struct AngleCached {
            float angle = 0;
            float sin = 0;
            float cos = 1;

            void CacheSinCos(float _angle) {
                if (angle != _angle) {
                    angle = _angle;
                    sin = std::sinf(angle);
                    cos = std::cosf(angle);
                }
            }
        } yaw, pitch, roll;
    } rotationCache;
};
