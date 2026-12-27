#include <cmath>
#include <cstdio>
#include <string_view>
#include <vector>

#include "core/free_camera.h"
#include "core/timeline/timeline.h"

namespace {
std::vector<GameData::Camera> Take(int length, int changeAt = -1) {
    std::vector<GameData::Camera> frames(length);
    for (int i = 0; i < length; ++i) {
        frames[i].matrix.c3.x = changeAt >= 0 && i >= changeAt ? 2.0f : 1.0f;
        frames[i].fov = 1.0f;
    }
    return frames;
}

std::vector<GameData::Camera> MixedTake() {
    auto frames = Take(3600);
    // Independent holds, with exact half-turns for lossless rotation comparisons.
    for (int i = 0; i < 3600; ++i) {
        frames[i].matrix.c3.x = static_cast<float>(i / 7);
        frames[i].fov = (i / 13) % 2 ? 1.5f : 1.0f;
        if ((i / 29) % 2) frames[i].matrix.rotation() = Quaternion(0, 1, 0, 0).toRotationMatrix();
    }
    return frames;
}

bool Recorder(const std::vector<GameData::Camera>& frames) {
    PathRecorder recorder;
    recorder.StartRecord();
    for (auto sample : frames) recorder.Update(&sample);
    recorder.EndRecord();
    if (recorder.GetFramesRecorded() != static_cast<int>(frames.size())) return false;

    for (int pass = 1; pass <= 2; ++pass) {
        recorder.StartPlay();
        int frame = 0;
        for (const auto& expected : frames) {
            if (!recorder.IsPlaying()) {
                std::printf("Pass %d stopped before frame %d\n", pass, frame);
                return false;
            }
            GameData::Camera camera{};
            recorder.Update(&camera);
            if (camera.matrix != expected.matrix || camera.fov != expected.fov) {
                std::printf("Pass %d frame %d mismatch in camera transform or FOV\n", pass, frame);
                return false;
            }
            ++frame;
        }
        if (recorder.IsPlaying()) {
            std::printf("Pass %d still playing after frame count %d\n", pass, frame);
            return false;
        }
    }
    return true;
}

bool TimelinePlayback(float start, float dt, float expectedTime, bool playing, float limit = 30) {
    FreeCamera controller;
    GameData::Camera camera{};
    GameData::GameRend rend{};
    rend.csDebugCam = &camera;
    Timeline timeline(controller);
    auto& track = timeline.GetFovTrack();
    track.SetInterpolationType(InterpolationType::Linear);
    track.AddKeyframe({ 1.0f, 0.0f });
    track.AddKeyframe({ 2.0f, 2.0f });
    auto& position = timeline.GetPosTrack();
    position.SetInterpolationType(InterpolationType::Linear);
    position.AddKeyframe({ float3(0), 0.0f });
    position.AddKeyframe({ float3(20, 0, 0), 2.0f });
    auto& rotation = timeline.GetRotTrack();
    rotation.SetInterpolationType(InterpolationType::Linear);
    rotation.AddKeyframe({ Quaternion(), 0.0f });
    rotation.AddKeyframe({ EulerAngles(1, 0, 0).toQuaternion(), 2.0f });
    timeline.SetMaxTime(limit);
    timeline.SetTime(start);
    timeline.Play();
    timeline.Update(&rend, dt);

    const float expectedFov = 1.0f + 0.5f * expectedTime;
    const float yaw = controller.GetRotation().yaw;
    if (timeline.GetTime() != expectedTime || timeline.IsPlaying() != playing || camera.fov != expectedFov
        || camera.matrix.c3.x != 10 * expectedTime || !(std::abs(yaw - 0.5f * expectedTime) < 1e-5f)) {
        std::printf("Got time=%g, playing=%d, FOV=%g, x=%g, yaw=%g\n",
            timeline.GetTime(), timeline.IsPlaying(), camera.fov, camera.matrix.c3.x, yaw);
        return false;
    }
    return true;
}
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const std::string_view test = argv[1];
    if (test == "recorder-empty") return !Recorder(Take(0));
    if (test == "recorder-single") return !Recorder(Take(1));
    if (test == "recorder-still") return !Recorder(Take(5));
    if (test == "recorder-hold") return !Recorder(Take(6, 5));
    if (test == "recorder-tail") return !Recorder(Take(5, 1));
    if (test == "recorder-mixed") return !Recorder(MixedTake());
    if (test == "timeline-midpoint") return !TimelinePlayback(0.75f, 0.25f, 1.0f, true);
    if (test == "timeline-end") return !TimelinePlayback(1.75f, 0.25f, 2.0f, false);
    if (test == "timeline-overshoot") return !TimelinePlayback(1.75f, 0.375f, 2.0f, false);
    if (test == "timeline-limit") return !TimelinePlayback(1.75f, 0.25f, 2.0f, false, 2.0f);
    return 2;
}
