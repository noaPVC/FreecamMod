#include "core/free_camera.h"
#include "core/features/capture_projection.h"
#ifdef FREECAM_DYNAMIC
#include "core/features/scenery_gate.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "ModUtils.h"

#include "core/events.h"
#include "core/game_data_manager.h"
#include "utils/debug.h"
#include "utils/math.h"
#ifdef FREECAM_IGCS
#include "gui/connector/connector_link.h"
#endif

void FreeCamera::OnConfigReload(const char* source) {
    ReloadFreeze(source);
    if (!isEnabled) return;
    ApplyGameOptions(true);
    if (m_gameRend) m_gameRend->EnableFreecam(disablePlayerControls);
}

void FreeCamera::ReloadFreeze(const char* source) {
    // Reload callbacks can run on the menu thread. Serialize only freeze transitions.
    std::lock_guard lock(freezeMutex);
    const auto config = ConfiguredFreeze();
    if (!isEnabled) {
        freezeStatus.store({config.game, config.player, config.entities, false});
        return;
    }
    
    if (configuredFreeze.game != config.game || configuredFreeze.player != config.player ||
        configuredFreeze.entities != config.entities) {
        configuredFreeze = config;
        ApplyFreezeState(config, source, "config_changed");
    } else {
        // Focus changes and unrelated UI edits must not undo the user's P toggle.
        const auto now = FlightTrace::Clock::now();
        const bool menu = std::string_view(source) == "menu";
        if (!menu || now >= nextMenuFreezeLog) {
            LogFreeze(source, "config_preserved", GetFreezeStatus(), suppressedReloads);
            suppressedReloads = 0;
            if (menu) nextMenuFreezeLog = now + std::chrono::seconds(2);
        } else ++suppressedReloads;
    }
}

void FreeCamera::Update(GameData::GameRend* gameRend, float deltaTime,
                        bool timelinePlaying, const GameData::ChrIns* player, Flight::Day day) {
    m_gameRend = gameRend;

    gameStateManager.UpdateOptions();

    GameData::Camera* freeCamera = gameRend->csDebugCam;
    GameData::Camera* playerCamera = gameRend->csPersCam1;
    if (!gameRend->IsFreecamEnabled()) {
#ifdef FREECAM_IGCS
        if (CameraLink::session.Enabled()) CameraLink::session.Camera(nullptr, false, false);
#endif
        if (isEnabled) {
            LOG_INFO("Freecam wasn't disabled properly, disabling now...");
            DisableCamera(gameRend);
        }

        if (playerCamera && (resetCameraState || isFirstEnable))
            savedCameraState = *playerCamera;

        return;
    }
    
    const bool locked = IsMovementLocked();
    const bool replay = pathRecorder.IsPlaying();
    const bool interpolating = cameraStateManager.IsInterpolating();
    const auto sample = [&](const GameData::Camera* camera) {
#ifdef FREECAM_DYNAMIC
        SceneryGate::gate.Update(camera, player, GameDataManager::WorldChrMan.address);
#endif
        if (flightTrace.IsCapturing()) {
            flightTrace.Record(camera, player, {
                locked, gameStateManager.IsGameFrozen(), gameStateManager.IsPlayerFrozen(),
                gameStateManager.AreEntitesFrozen(), timelinePlaying, pathRecorder.IsRecording(),
                replay, interpolating, day, timelinePlaying ? traceTiming : Flight::Timing{}
            }, FlightTrace::Clock::now(), GameDataManager::WorldChrMan.address);
        }
    };
    if (!freeCamera || !playerCamera) {
#ifdef FREECAM_IGCS
        if (CameraLink::session.Enabled()) CameraLink::session.Camera(nullptr, false, false);
#endif
        sample(nullptr);
        return;
    }
    if (clearRequested.exchange(false)) {
        ClearMotion();
        LOG_INFO("motion.clear source=menu outcome=cleared");
    }
    if (locked || wasLocked) {
        // Discard both inertia and input collected during the unlock frame.
        if (locked != wasLocked) {
            LOG_INFO("lock.apply enabled=%d cleared_inertia=%d timeline=%d replay=%d slots=%d", locked,
                velocity.lengthSquared() > 0 || yawPitchVelocity.lengthSquared() > 0 || zoomVelocity || rollVelocity,
                timelinePlaying, replay, interpolating);
        }
        ClearMotion();
        holdRotation = holdFov = true;
        if (rotationEdited) WriteRotation(freeCamera);
    } else {
        UpdatePosition(freeCamera, deltaTime);
        if (mouseDelta.x || mouseDelta.y || gamepadDelta.x || gamepadDelta.y || rollVelocity)
            holdRotation = false;
        if (!holdRotation || rotationEdited) UpdateRotation(freeCamera, deltaTime);
        if (zoomVelocity) holdFov = false;
        if (!holdFov) UpdateFov(freeCamera, deltaTime);
        UpdateVelocity(deltaTime);
        UpdateZoomVelocity(deltaTime);
    }
    rotationEdited = false;

    pathRecorder.Update(freeCamera);
    if (frameStepper.GetFramesToStep() > 0) {
        std::lock_guard lock(freezeMutex);
        frameStepper.Update();
    }

    cameraStateManager.Update(freeCamera, &rotation, deltaTime);

    // Recorder and state playback can replace the basis without touching the Euler cache.
    if (holdRotation && (locked != wasLocked || replay || interpolating)) ReadHeldRotation(*freeCamera);
    wasLocked = locked;

    FinishShot(gameRend, deltaTime, timelinePlaying, replay || interpolating);
#ifdef FREECAM_IGCS
    if (CameraLink::session.Enabled()) {
        const bool busy = timelinePlaying || replay || interpolating || pathRecorder.IsRecording() ||
                          manualShake.enabled || timelineShake.enabled;
        CameraLink::session.Camera(isEnabled ? freeCamera : nullptr, locked, busy);
    }
#endif
    if (isEnabled && freeCamera!=playerCamera)
        displayedProjection=CaptureProjection::control.Apply(*freeCamera);
    sample(freeCamera);
}

void FreeCamera::ChangeMotion(int mode, const char* reason) {
    if (motionMode == mode) return;
    LOG_INFO("motion.shake source=%s from=%d to=%d frames=%u rejected=%u", reason, motionMode, mode,
        motionFrames, invalidMotion);
    motionFrames = invalidMotion = 0;
    manualSeconds = 0;
    motionMode = mode;
}

void FreeCamera::FinishShot(GameData::GameRend* rend, float dt, bool timeline, bool playback) {
    // Recorder and slots already saw the clean pose. The next update reloads this
    // copy before input, while the flight trace sees the actual displayed result.
    SaveCameraState(rend);
    const auto& channel = timeline ? timelineShake : manualShake;
    const int mode = !playback && channel.enabled && (timeline || !IsMovementLocked()) ? (timeline ? 2 : 1) : 0;
    ChangeMotion(mode, playback ? "replay_or_slots" : timeline ? "timeline" : IsMovementLocked() ? "lock" : "manual");
    displayedShake = false;
    if (!mode) return;
    auto settings = channel.Settings();
    ++motionFrames;
    displayedShake = ShotMotion::Apply(*rend->csDebugCam, settings, timeline ? timelineSeconds : manualSeconds);
    if (!displayedShake && (settings.centimetres || settings.degrees) && ++invalidMotion == 1)
        LOG_WARN("motion.shake outcome=skipped reason=invalid_input mode=%d", mode);
    if (!timeline && std::isfinite(dt) && dt > 0) manualSeconds += dt;
}

void FreeCamera::Toggle() {
    if (m_gameRend) Toggle(m_gameRend);
}

void FreeCamera::Toggle(GameData::GameRend* rend) {
    rend->IsFreecamEnabled() ? DisableCamera(rend) : EnableCamera(rend);
    EventBus::Emit(Event::ToggleFreecam{ .isEnabled = isEnabled });
}

void FreeCamera::EnableCamera(GameData::GameRend* rend) {
    GameData::Camera* freeCamera = rend->csDebugCam;
    GameData::Camera* playerCamera = rend->csPersCam1;
    if (!freeCamera || !playerCamera) return;

    if (resetCameraState || isFirstEnable) {
        ResetCameraState(freeCamera, playerCamera, "enable");
        isFirstEnable = false;
    } else {
        *freeCamera = savedCameraState;
        ReadHeldRotation(*freeCamera);
    }
    lockRequested = false;
    wasLocked = rotationEdited = holdFov = false;
    holdRotation = true;
    tiltHeld = suppressTilt = false;
    ClearMotion();

    ApplyGameOptions(true);
    std::lock_guard lock(freezeMutex);
    configuredFreeze = ConfiguredFreeze();
    ApplyFreezeState(configuredFreeze, "enable", "session");

    rend->EnableFreecam(disablePlayerControls);
    isEnabled = true;
    if (auto* input = Input::GetInstance()) input->SetCameraEnabled(true);
    LOG_INFO("freecam.start movement_lock=0");
}

void FreeCamera::DisableCamera(GameData::GameRend* rend) {
#ifdef FREECAM_IGCS
    if (CameraLink::session.Enabled()) {
        CameraLink::session.Camera(nullptr, false, false);
        LoadCameraState(rend);
    }
#endif
    if (displayedShake || displayedProjection) LoadCameraState(rend);
    ChangeMotion(0, "disable");
    clearRequested = false;
    if (auto* input = Input::GetInstance()) input->SetCameraEnabled(false);
    rend->DisableFreecam();
    isEnabled = false;
    LOG_INFO("freecam.stop lock_reset=%d", lockRequested.exchange(false));
    flightTrace.Stop("freecam_off");
#ifdef FREECAM_DYNAMIC
    SceneryGate::gate.StopCamera();
#endif

    if (pathRecorder.IsRecording()) pathRecorder.EndRecord("freecam_off");
    if (pathRecorder.IsPlaying()) pathRecorder.EndPlay("freecam_off");

    ApplyGameOptions(false);
    std::lock_guard lock(freezeMutex);
    auto state = ConfiguredFreeze();
    state.requested = false;
    ApplyFreezeState(state, "disable", "session");
}

void FreeCamera::DisableCamera() {
    if (!m_gameRend) {
        LOG_WARN("FieldArea or gameRend is null in FreeCamera::DisableCamera");
        return;
    }

    DisableCamera(m_gameRend);
}

void FreeCamera::ResetCameraState(GameData::GameRend* gameRend) {
    GameData::Camera* freeCamera = gameRend->csDebugCam;
    GameData::Camera* playerCamera = gameRend->csPersCam1;
    if (!freeCamera || !playerCamera) return;
    ResetCameraState(freeCamera, playerCamera, "reset");
}

void FreeCamera::ApplyCommands(const Input::Commands& commands, GameData::GameRend* rend,
                               bool timelinePlaying, bool resetY) {
    if (!isEnabled || !rend || !rend->IsFreecamEnabled()) return;
    for (auto action : commands) {
        switch (action) {
            case ActionType::ToggleFreeze: ToggleFreeze(); break;
            case ActionType::CycleFreezeTarget: CycleFreezeTarget(); break;
            case ActionType::ResetSettings: ResetCameraState(rend); break;
            case ActionType::ResetRoll: ResetRoll(rend, timelinePlaying, resetY); break;
            default: break;
        }
    }
}

namespace {
bool MatchesHeading(const EulerAngles& rotation, const float3& forward) {
    const float cp = std::cos(rotation.pitch);
    const float3 cached{std::sin(rotation.yaw) * cp, -std::sin(rotation.pitch), std::cos(rotation.yaw) * cp};
    return (cached - forward).lengthSquared() < 1e-12f;
}
}

bool FreeCamera::ResetRoll(GameData::GameRend* rend, bool timelinePlaying, bool fullReset) {
    const auto start = FlightTrace::Clock::now();
    auto* camera = rend ? rend->csDebugCam : nullptr;
    const char* reason = nullptr;
    if (!isEnabled || !rend || !rend->IsFreecamEnabled()) reason = "freecam_off";
    else if (!camera) reason = "no_camera";
    else if (fullReset) reason = "full_reset";
    else if (timelinePlaying) reason = "timeline";
    else if (pathRecorder.IsPlaying()) reason = "replay";
    else if (cameraStateManager.IsInterpolating()) reason = "slots";
    else {
        const auto forward = camera->forward();
        const auto right = camera->right();
        if (!(std::abs(forward.lengthSquared() - 1) < 0.01f && std::abs(right.lengthSquared() - 1) < 0.01f &&
              std::abs(float3::dot(forward, right)) < 0.01f)) {
            reason = "invalid_basis";
        } else {
            // A replay can replace the basis without touching the Euler cache. Keep a matching
            // manual heading even at a pole or beyond vertical, where Euler angles are ambiguous.
            if (!MatchesHeading(rotation, forward)) ReadHeldRotation(*camera);
            rollVelocity = rotation.roll = 0;
            suppressTilt = tiltHeld;
            rotationEdited = false;
            holdRotation = yawPitchVelocity.lengthSquared() == 0;
            holdFov = zoomVelocity == 0;
            const float3 level{std::cos(rotation.yaw), 0, -std::sin(rotation.yaw)};
            camera->matrix.c0 = float4(level, 0);
            camera->matrix.c1 = float4(float3::cross(forward, level), 0);
        }
    }

    LOG_INFO("roll.reset source=key outcome=%s reason=%s lock=%d recording=%d tilt_held=%d us=%.1f",
        reason ? "ignored" : "accepted", reason ? reason : "leveled", IsMovementLocked(),
        pathRecorder.IsRecording(), tiltHeld, std::chrono::duration<double, std::micro>(FlightTrace::Clock::now() - start).count());
    return !reason;
}

void FreeCamera::ClearMotion() {
    velocity = 0;
    yawPitchVelocity = 0;
    zoomVelocity = rollVelocity = 0;
    mouseDelta = 0;
    gamepadDelta = 0;
    isSprinting = false;
}

void FreeCamera::ReadHeldRotation(const GameData::Camera& camera) {
    const auto f = camera.forward();
    const auto r = camera.right();
    // Keep an exactly matching manual heading across lock transitions.
    if (rotation.roll == 0 && MatchesHeading(rotation, f) &&
        (r - float3(std::cos(rotation.yaw), 0, -std::sin(rotation.yaw))).lengthSquared() < 1e-12f) return;
    rotation = camera.GetEuler();
}

void FreeCamera::UpdatePosition(GameData::Camera* camera, float dt) {
    const float cameraSpeed = speed * (isSprinting ? speedMult : 1.0f) * dt;

    const float3& right = camera->right();
    const float3& forward = camera->forward();
    float3 vel = right * velocity.x + forward * velocity.z + float3(0.0f, velocity.y, 0.0f);

    if (vel.lengthSquared() > 1.0f) vel = vel.normalized();

    camera->matrix.position() += vel * cameraSpeed;
}

void FreeCamera::UpdateRotation(GameData::Camera* freeCamera, float dt) {
    RotationCache& c = rotationCache;

    if (invert_camera_x) {
		mouseDelta.x = -mouseDelta.x;
		gamepadDelta.x = -gamepadDelta.x;
    }
	if (invert_camera_y) {
        mouseDelta.y = -mouseDelta.y;
        gamepadDelta.y = -gamepadDelta.y;
	}

    float _tiltSpeed = smoothCameraRotation ? smoothTiltSpeed : tiltSpeed;
    rotation.roll += rollVelocity * _tiltSpeed * dt;
    c.roll.CacheSinCos(rotation.roll);

    const float _sensitivity = smoothCameraRotation ? smoothSensitivity * 10.0f * dt : sensitivity;
    const float sens = _sensitivity * ComputeZoomFactor(freeCamera->fov) * 0.001f;
	const float2 devicesDelta = (float2)mouseDelta + gamepadDelta * 60.0f;
    yawPitchVelocity += devicesDelta.rotated(-c.roll.sin, c.roll.cos);

    // todo: make pitch limit depend on roll
    rotation.yaw += yawPitchVelocity.x * sens;
    rotation.pitch += yawPitchVelocity.y * sens;
    if (pitchLimit) rotation.pitch = std::clamp<float>(rotation.pitch, -pitchLimit, pitchLimit);

    WriteRotation(freeCamera);

    if (!smoothCameraRotation) {
        yawPitchVelocity = float2();
        rollVelocity = 0;
        return;
    }

    float factor = Math::fastEase(rotationDamping * dt);
    yawPitchVelocity *= factor;
    rollVelocity *= factor;
    if (yawPitchVelocity.lengthSquared() < 0.001f) yawPitchVelocity = float2();
    if (std::abs(rollVelocity) < 0.001f) rollVelocity = 0;
}

void FreeCamera::WriteRotation(GameData::Camera* freeCamera) {
    auto& c = rotationCache;
    c.roll.CacheSinCos(rotation.roll);
    c.yaw.CacheSinCos(rotation.yaw);
    c.pitch.CacheSinCos(rotation.pitch);

    float3 forward = { c.yaw.sin * c.pitch.cos, -c.pitch.sin, c.yaw.cos * c.pitch.cos };
    float3 right = { c.yaw.cos, 0.0f, -c.yaw.sin };
    float3 up = float3::cross(forward, right);

    float3 rolledRight = right * c.roll.cos + up * c.roll.sin;
    float3 rolledUp = up * c.roll.cos - right * c.roll.sin;

    freeCamera->matrix.c0 = float4(rolledRight, 0.0f);
    freeCamera->matrix.c1 = float4(rolledUp, 0.0f);
    freeCamera->matrix.c2 = float4(forward, 0.0f);
}

void FreeCamera::UpdateFov(GameData::Camera* camera, float dt) {
    float maxZoomStep = 0.05f;
    float zoom = zoomVelocity * zoomSpeed * ComputeZoomFactor(camera->fov) * dt;
    AddFov(camera, std::clamp(zoom, -maxZoomStep, maxZoomStep));
}

void FreeCamera::UpdateVelocity(float dt) {
    if (!smoothCameraMovement) {
        velocity = float3(0);
        return;
    }

    velocity *= Math::fastEase(movementDamping * dt);
    if (velocity.lengthSquared() < 0.001f) velocity = float3(0);
}

void FreeCamera::UpdateZoomVelocity(float dt) {
    if (!smoothCameraZoom) { zoomVelocity = 0; return; }
    zoomVelocity *= 1.0f / (1.0f + zoomDamping * dt);
    if (std::abs(zoomVelocity) < 0.001f) zoomVelocity = 0;
}

FreeCamera::FreezeStatus FreeCamera::ConfiguredFreeze() const {
    return {freezeGame, freezePlayer, freezeEntities, freezeGame || freezePlayer || freezeEntities};
}

void FreeCamera::ToggleFreeze() {
    std::lock_guard lock(freezeMutex);
    if (!isEnabled) return;
    auto state = GetFreezeStatus();
    state.requested = state.HasTarget() && !state.requested;
    ApplyFreezeState(state, "key", "toggle");
    freezeNotice.store({state, true, false});
}

void FreeCamera::CycleFreezeTarget() {
    std::lock_guard lock(freezeMutex);
    if (!isEnabled) return;
    const auto current = GetFreezeStatus();
    FreezeStatus next{true, false, false, current.HasRequest()};
    if (current.game) next = {false, true, false, current.requested};
    else if (current.player && !current.entities) next = {false, false, true, current.requested};
    ApplyFreezeState(next, "key", "cycle");
    freezeNotice.store({next, true, true});
}

void FreeCamera::ApplyFreezeState(FreezeStatus state, const char* source, const char* reason) {
    const auto previous = GetFreezeStatus();
    // An in-flight step must not restore the superseded target on its final frame.
    frameStepper.Reset();
    freezeNotice.store({});
    freezeStatus.store(state);
    gameStateManager.FreezeGame(state.requested && state.game);
    gameStateManager.FreezeEntities(state.requested && state.entities && !state.game);
    gameStateManager.FreezePlayer(state.requested && state.player && !state.game);
    LogFreeze(source, reason, previous, suppressedReloads);
    suppressedReloads = 0;
}

void FreeCamera::LogFreeze(const char* source, const char* reason, FreezeStatus previous, unsigned suppressed) const {
    const auto f = GetFreezeStatus();
    const bool none = !f.game && !f.player && !f.entities;
    LOG_INFO("freeze.request source=%s outcome=%s reason=%s requested=%d game=%d player=%d entities=%d "
        "tracked_game=%d tracked_player=%d tracked_entities=%d pause_available=%d lock=%d input=%s "
        "from=\"%s\" target=\"%s\" previous_request=%d suppressed=%u",
        source, none ? "no_target" : "requested", reason, f.HasRequest(),
        f.requested && f.game, f.requested && f.player && !f.game, f.requested && f.entities && !f.game,
        gameStateManager.IsGameFrozen(), gameStateManager.IsPlayerFrozen(), gameStateManager.AreEntitesFrozen(),
        GameDataManager::GamePausePatch.address != 0, IsMovementLocked(),
        Input::TimelineOwnsInput() ? "timeline" : "camera", previous.Target(), f.Target(), previous.HasRequest(), suppressed);
}

void FreeCamera::ApplyGameOptions(bool enabled) {
    gameStateManager.ConfigureOptions(enabled && hideHud, enabled && disableAntiAliasing, enabled && disableMotionBlur);
    gameStateManager.RemoveVignette(enabled && removeVignette);
    gameStateManager.RemoveChromaticAberration(enabled && removeChromaticAberration);
}

void FreeCamera::ResetCameraState(GameData::Camera* freeCamera, GameData::Camera* playerCamera, const char* source) {
    ChangeMotion(0, "reset");
    displayedShake = false;
    ClearMotion();
    CopyPositionAndFov(freeCamera, playerCamera);
    CopyRotation(freeCamera, playerCamera);
    speed = defaultSpeed;
    rotation = freeCamera->GetEuler();
    rotationEdited = false;
    holdRotation = true;
    savedCameraState = *freeCamera;
    const auto f = freeCamera->forward();
    LOG_INFO("camera.orientation source=%s outcome=adopted pole=%d hold_idle=1", source, std::hypot(f.x, f.z) <= 1e-6f);
}

void FreeCamera::CopyPositionAndFov(GameData::Camera* toCamera, GameData::Camera* fromCamera) {
    std::memcpy(&toCamera->matrix.c3, &fromCamera->matrix.c3, sizeof(fromCamera->matrix.c3) + sizeof(fromCamera->fov));
}

void FreeCamera::CopyRotation(GameData::Camera* toCamera, GameData::Camera* fromCamera) {
    std::memcpy(&toCamera->matrix, &fromCamera->matrix, sizeof(float4) * 3);
}

float FreeCamera::ComputeZoomFactor(float fov) {
    const float min_fov = 0.00001, max_fov = 3.14f;
    float t = Math::clamp((fov - min_fov) / (max_fov - min_fov));
    return Math::quadraticEaseOut(t);
}
