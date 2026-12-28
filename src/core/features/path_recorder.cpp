#include "core/features/path_recorder.h"

#include "core/events.h"
#include "utils/debug.h"

void PathRecorder::Record(const char* source) {
    isRecording ? EndRecord(source) : StartRecord(source);
    EventBus::Emit(Event::Record{ .isEnabled = isRecording });
}

void PathRecorder::PlayRecord(const char* source) {
    isPlaying ? EndPlay(source) : StartPlay(source);
}

void PathRecorder::StartRecord(const char* source) {
    if (isPlaying) {
        LOG_WARN("recorder.reject source=%s reason=replaying", source);
        return;
    }
    LOG_INFO("recorder.start source=%s channel_capacity=%zu", source, positions.MAX_FRAMES);
    started = std::chrono::steady_clock::now();
    Clear();
    isRecording = true;
}

void PathRecorder::EndRecord(const char* reason) {
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    const size_t dropped = positions.dropped + rotations.dropped + fovs.dropped;
    LOG_INFO("recorder.stop reason=%s frames=%d seconds=%.3f positions=%zu rotations=%zu fovs=%zu dropped=%zu",
        reason, framesRecorded, seconds, positions.framesData.size(), rotations.framesData.size(),
        fovs.framesData.size(), dropped);
    if (dropped) LOG_WARN("recorder.incomplete reason=channel_capacity dropped=%zu", dropped);

    isRecording = false;
}

void PathRecorder::StartPlay(const char* source) {
    if (isRecording) {
        EndRecord("replay");
    }

    if (!framesRecorded) {
        LOG_WARN("replay.reject source=%s reason=empty", source);
        return;
    }

    LOG_INFO("replay.start source=%s requested=%d", source, framesRecorded);
    started = std::chrono::steady_clock::now();
    framesPlayed = 0;
    isPlaying = true;
    EventBus::Emit(Event::PlayRecord{ .isEnabled = true });
}

void PathRecorder::EndPlay(const char* reason) {
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    LOG_INFO("replay.stop reason=%s requested=%d observed=%d seconds=%.3f fps=%.2f", reason,
        framesRecorded, framesPlayed, seconds, seconds > 0 ? framesPlayed / seconds : 0.0);
    isPlaying = false;
    framesPlayed = 0;

    positions.Restart();
    rotations.Restart();
    fovs.Restart();
    EventBus::Emit(Event::PlayRecord{ .isEnabled = false });
}

void PathRecorder::RecordFrame(const GameData::Camera* camera) {
    positions.Record(framesRecorded, camera->matrix.position());
    rotations.Record(framesRecorded, Quaternion::fromRotationMatrix(camera->matrix.rotation()));
    fovs.Record(framesRecorded, camera->fov);

    ++framesRecorded;
}

void PathRecorder::PlayNextFrame(GameData::Camera* camera) {
    camera->matrix.position() = positions.GetNextFrameData(framesPlayed);
    camera->matrix.rotation() = rotations.GetNextFrameData(framesPlayed).toRotationMatrix();
    camera->fov = fovs.GetNextFrameData(framesPlayed);

    ++framesPlayed;

    if (framesPlayed >= framesRecorded) {
        EndPlay("complete");
    }
}

void PathRecorder::Clear() {
    positions.Clear();
    rotations.Clear();
    fovs.Clear();

    framesPlayed = 0;
    framesRecorded = 0;
}
