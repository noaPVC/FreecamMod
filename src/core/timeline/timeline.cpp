#include "core/timeline/timeline.h"
#include "core/free_camera.h"

namespace {
using Clock = std::chrono::steady_clock;

// The quaternion helpers use matrix rows. GameData stores basis vectors as columns.
Quaternion Orientation(const GameData::Camera& camera) {
    auto r = camera.right(), u = camera.up(), f = camera.forward();
    return Quaternion::fromRotationMatrix({{r.x,u.x,f.x}, {r.y,u.y,f.y}, {r.z,u.z,f.z}});
}
}

bool Timeline::Configure(Repeat repeat, float rate, float holdSeconds) {
    std::lock_guard lock(transport);
    if (IsPlaying() || unsigned(repeat)>unsigned(Repeat::Reverse) ||
        !(rate>=.1f && rate<=4 && holdSeconds>=0 && holdSeconds<=10)) {
        LOG_WARN("timeline.transport source=sequencer outcome=rejected reason=busy_or_limits");
        return false;
    }
    if (repeat!=PlaybackMode()) backwards=false;
    mode=unsigned(repeat);
    speed=rate;
    lead=holdSeconds;
    LOG_INFO("timeline.transport source=sequencer outcome=ready mode=%u rate=%.2f hold_s=%.2f",mode,speed,lead);
    return true;
}

bool Timeline::SetRelative(bool enabled) {
    std::lock_guard lock(transport);
    if (IsPlaying()) return false;
    relative = enabled;
    relativeIssue = nullptr;
    LOG_INFO("timeline.relative source=sequencer enabled=%d", enabled);
    return true;
}

bool Timeline::Play(const char* source) {
    if (IsPlaying() || !editor.Valid() || !editor.Count()) {
        LOG_WARN("timeline.play source=%s outcome=ignored reason=busy_empty_or_invalid", source);
        return false;
    }
    relativeIssue = nullptr;
    if (relative && editor.position.GetKeyframes().empty()) {
        relativeIssue = "Add a position key for player-relative playback.";
        LOG_WARN("timeline.relative source=%s outcome=rejected reason=no_position", source);
        return false;
    }
    const auto began = Clock::now();
    SequenceMotion prepared;
    prepared.shot = editor;
    prepared.Prepare();
    const float last = editor.LastTime();
    const float end = last > 0 ? last : editor.duration;
    const auto now = Clock::now();
    std::lock_guard lock(transport);
    translation.Reset();
    std::swap(playback, prepared); // The displaced vectors are destroyed after unlocking.
    requestedEnd = end;
    const auto repeat=PlaybackMode();
    if (repeat==Repeat::Reverse) {
        if (GetTime()<=0 || GetTime()>end) time=end;
    } else if (repeat==Repeat::PingPong) {
        if (GetTime()>=end) { time=end; backwards=true; }
        if (GetTime()<=0) backwards=false;
    } else if (GetTime()>=end) time=0;
    elapsed=GetTime();
    hold=(elapsed==0 || (repeat==Repeat::Reverse && elapsed==end)) ? lead : 0;
    remaining=float(hold);
    turns=0;
    started = now;
    playbackFrames = 0;
    if (!++playbackId) ++playbackId;
    editPosition.reset();
    editFov.reset();
    playing = true;
    LOG_INFO("timeline.transport source=%s mode=%u rate=%.2f hold_s=%.2f direction=%d",source,mode,speed,hold,
        (backwards || repeat==Repeat::Reverse)?-1:1);
    LOG_INFO("timeline.start source=%s start_s=%.4f requested_end_s=%.4f limit_s=%.4f keys=%zu constant=%d ease=%d arc_samples=%zu prepare_ms=%.3f play_id=%u",
        source, elapsed, requestedEnd, editor.duration, editor.Count(), editor.constantSpeed, int(editor.ease),
        playback.Samples(), std::chrono::duration<double, std::milli>(now - began).count(), playbackId);
    return true;
}

void Timeline::StopLocked(const char* reason) {
    if (!playing.exchange(false)) return;
    translation.Reset();
    remaining=0;
    LOG_INFO("timeline.transport source=stop mode=%u turns=%llu remaining_s=%.3f",mode,turns,hold);
    LOG_INFO("timeline.stop reason=%s requested_end_s=%.4f observed_s=%.4f frames=%u wall_s=%.3f skipped=%u",
        reason, requestedEnd, GetTime(), playbackFrames, std::chrono::duration<double>(Clock::now() - started).count(),
        skipped.exchange(0));
}

void Timeline::StopPlay(const char* reason) {
    std::lock_guard lock(transport);
    StopLocked(reason);
}

void Timeline::Deactivate() {
    std::unique_lock lock(transport, std::try_to_lock);
    if (!lock) return;
    StopLocked("freecam_off");
    sample.reset();
    editPosition.reset();
    editFov.reset();
}

bool Timeline::Update(GameData::GameRend* rend, float dt, uintptr_t worldPointer, const GameData::ChrIns* player) {
    auto* camera = rend ? rend->csDebugCam : nullptr;
    if (!camera) return false;
    std::unique_lock lock(transport, std::try_to_lock);
    if (!lock) { ++skipped; return false; }
    const bool active = IsPlaying();
    if (active) {
        if (!std::isfinite(dt) || dt < 0) { StopLocked("invalid_delta"); return false; }
        ++playbackFrames;
        const double wait=std::min(hold,double(dt));
        hold-=wait;
        remaining=float(hold);
        const double step=(double(dt)-wait)*speed;
        const double end=requestedEnd;
        const auto repeat=PlaybackMode();
        const bool reverse=repeat==Repeat::Reverse;
        // Fold a large delta in one operation. All tracks, trace timestamps
        // and camera shake consume the same folded playhead.
        if (repeat==Repeat::PingPong) {
            const double phase=(backwards?2*end-elapsed:elapsed)+step;
            const double next=std::fmod(phase,2*end);
            const double count=std::floor(phase/end)-(backwards?1:0);
            turns+=uint64_t(std::clamp(count,0.,1.e9));
            backwards=next>=end;
            elapsed=backwards?2*end-next:next;
        } else {
            elapsed+=reverse?-step:step;
            if (repeat==Repeat::Loop && elapsed>=end) {
                turns+=uint64_t(std::min(std::floor(elapsed/end),1.e9));
                elapsed=std::fmod(elapsed,end);
            }
        }
        const float t=float(std::clamp(elapsed,0.,end));
        const auto& s = playback.shot;
        if (freeCamera.GetPathRecorder().IsPlaying() || freeCamera.GetCameraStateManager().IsInterpolating()) {
            relativeIssue = "Timeline stopped for replay or slot interpolation.";
            StopLocked("other_playback");
            return false;
        }
        if (!s.position.GetKeyframes().empty()) {
            auto position = playback.Position(t);
            if (relative) {
                const auto observation = Flight::Observe(Flight::Build::Unsupported, nullptr, player, worldPointer);
                const auto result = translation.Offset(observation.player, position);
                if (result == ShotMotion::Follow::Missing || result == ShotMotion::Follow::Discontinuity ||
                    !SequenceLimits::Valid(position)) {
                    const bool missing = result == ShotMotion::Follow::Missing;
                    relativeIssue = missing ? "Stopped. Player position unavailable." : "Stopped. Player or origin jumped.";
                    StopLocked(missing ? "player_unavailable" : "player_discontinuity");
                    return false;
                }
                if (result == ShotMotion::Follow::Started) LOG_INFO("timeline.relative outcome=anchored limit_m=32");
            }
            camera->matrix.position() = position;
        }
        time = t;
        freeCamera.SetTimelineSampleTime(t);
        if (freeCamera.GetFlightTrace().IsCapturing()) {
            const auto input = [&](const auto& channel) -> std::optional<float> {
                if (channel.GetKeyframes().empty()) return {};
                return playback.ChannelTime(channel, t);
            };
            freeCamera.SetTraceTiming({playbackId, t, requestedEnd, input(s.position), input(s.rotation),
                                       input(s.fov), s.constantSpeed});
        } else freeCamera.SetTraceTiming({});
        if (!s.fov.GetKeyframes().empty())
            freeCamera.SetTimelineFov(*camera, std::clamp(s.fov.Evaluate(playback.ChannelTime(s.fov, t)),
                SequenceLimits::MinFov, SequenceLimits::MaxFov));
        if (!s.rotation.GetKeyframes().empty())
            freeCamera.SetTimelineRotation(*camera, s.rotation.Evaluate(playback.ChannelTime(s.rotation, t)));
        if (repeat==Repeat::Once && t>=requestedEnd) StopLocked(elapsed>end ? "overshoot" : "end");
        if (reverse && t<=0) StopLocked(elapsed<0 ? "overshoot" : "end");
    } else {
        if (editPosition) camera->matrix.position() = *editPosition;
        if (editFov) freeCamera.SetTimelineFov(*camera, *editFov);
        editPosition.reset();
        editFov.reset();
    }
    sample = Sample{camera->matrix.position(), Orientation(*camera), camera->fov};
    return active;
}

bool Timeline::SyncEditor() {
    std::lock_guard lock(transport);
    if (!sample) return false;
    editor.position.SetData(editPosition.value_or(sample->position));
    editor.fov.SetData(editFov.value_or(sample->fov));
    editor.rotation.SetData(sample->rotation);
    return true;
}

void Timeline::Preview(float3 p) {
    std::lock_guard lock(transport);
    if (sample && !IsPlaying() && SequenceLimits::Valid(p)) editPosition = p;
}
void Timeline::Preview(float fov) {
    std::lock_guard lock(transport);
    if (sample && !IsPlaying() && SequenceLimits::Valid(fov)) editFov = fov;
}

bool Timeline::Replace(Sequence document) {
    if (IsPlaying() || !document.Valid()) return false;
    document.position.SelectAll(false);
    document.rotation.SelectAll(false);
    document.fov.SelectAll(false);
    editor = std::move(document);
    relativeIssue = nullptr;
    ++generation;
    ++revision;
    std::lock_guard lock(transport);
    time = 0;
    backwards=false;
    editPosition.reset();
    editFov.reset();
    return true;
}

void Timeline::SetTime(float value) {
    if (!IsPlaying() && std::isfinite(value)) {
        time=std::clamp(value,0.f,editor.duration);
        backwards=false;
    }
}

bool Timeline::SetMaxTime(float value) {
    if (IsPlaying() || !(value > 0 && value <= SequenceLimits::Duration && value >= editor.LastTime())) return false;
    if (value != editor.duration) {
        editor.duration = value;
        ++revision;
        SetTime(GetTime());
    }
    return true;
}

bool Timeline::SetMotion(bool constantSpeed, Ease ease) {
    if (IsPlaying() || static_cast<unsigned>(ease) > static_cast<unsigned>(Ease::Smooth)) return false;
    if (editor.constantSpeed != constantSpeed || editor.ease != ease) {
        editor.constantSpeed = constantSpeed;
        editor.ease = ease;
        ++revision;
        LOG_INFO("timeline.motion source=editor constant=%d ease=%d", constantSpeed, int(ease));
    }
    return true;
}

bool Timeline::AddAllKeyframes(float t) {
    if (IsPlaying() || t > editor.duration || !editor.position.CanAdd(t, editor.position.GetData()) ||
        !editor.rotation.CanAdd(t, editor.rotation.GetData()) || !editor.fov.CanAdd(t, editor.fov.GetData())) return false;
    editor.position.AddKeyframe(t);
    editor.rotation.AddKeyframe(t);
    editor.fov.AddKeyframe(t);
    return true;
}

void Timeline::SelectAllKeyframes() {
    if (IsPlaying()) return;
    editor.position.SelectAll();
    editor.rotation.SelectAll();
    editor.fov.SelectAll();
}

void Timeline::DeleteSelectedKeyframes() {
    if (IsPlaying()) return;
    const auto before = editor.Count();
    editor.position.DeleteSelectedKeyframes();
    editor.rotation.DeleteSelectedKeyframes();
    editor.fov.DeleteSelectedKeyframes();
    if (before != editor.Count()) LOG_INFO("timeline.delete source=key removed=%zu remaining=%zu", before-editor.Count(), editor.Count());
}
