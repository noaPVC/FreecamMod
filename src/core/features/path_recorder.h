#pragma once
#include <vector>
#include <chrono>

#include "core/game_data/game_data.h"

class PathRecorder {
    template<typename T>
    struct FrameDataBuffer {
        static constexpr size_t MAX_FRAMES = 100000;

        struct FrameData {
            int frame = 0;
            T data;
        };

        size_t currentIndex = 0;
        size_t dropped = 0;
        std::vector<FrameData> framesData;

        void Record(int frame, T data) {
            if (framesData.empty() || framesData.back().data != data) {
                if (framesData.size() >= MAX_FRAMES) {
                    ++dropped;
                    return;
                }
                framesData.push_back(FrameData{ frame, data });
            }
        }

        const T& GetNextFrameData(int frame) {
            // Frame zero is always recorded. Hold each sample until the next change.
            while (currentIndex + 1 < framesData.size() && framesData[currentIndex + 1].frame <= frame) {
                ++currentIndex;
            }
            return framesData[currentIndex].data;
        }

        void Restart() {
            currentIndex = 0;
        }

        void Clear() {
            Restart();
            dropped = 0;
            framesData.clear();
        }
    };

    int framesRecorded = 0;
    int framesPlayed = 0;

    FrameDataBuffer<float3> positions;
    FrameDataBuffer<Quaternion> rotations;
    FrameDataBuffer<float> fovs;

    bool isRecording = false;
    bool isPlaying = false;
    std::chrono::steady_clock::time_point started{};

    void RecordFrame(const GameData::Camera* camera);
    void PlayNextFrame(GameData::Camera* camera);
    void Clear();

public:
    void Update(GameData::Camera* camera) {
        if (isRecording) RecordFrame(camera);
        if (isPlaying) PlayNextFrame(camera);
    }

    void Record(const char* source = "api");
    void PlayRecord(const char* source = "api");
    void StartRecord(const char* source = "api");
    void EndRecord(const char* reason = "api");
    void StartPlay(const char* source = "api");
    void EndPlay(const char* reason = "api");

    bool IsRecording() const { return isRecording; }
    bool IsPlaying() const { return isPlaying; }

    int GetFramesRecorded() const { return framesRecorded; }
    int GetFramesPlayed() const { return framesPlayed; }
};
