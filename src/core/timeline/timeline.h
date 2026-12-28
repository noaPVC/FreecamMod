#pragma once
#include "core/timeline/motion.h"
#include "core/features/shot_motion.h"
#include "core/game_data/game_data.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>

class FreeCamera;

class Timeline {
    // The render thread owns the document. The camera only reads a prepared copy.
    Sequence editor;
    uint64_t revision = 0, generation = 0;
    FreeCamera& freeCamera;

    std::mutex transport;
    SequenceMotion playback;
    struct Sample { float3 position; Quaternion rotation; float fov; };
    std::optional<Sample> sample;
    std::optional<float3> editPosition;
    std::optional<float> editFov;
    std::atomic<float> time{0};
    std::atomic<bool> playing{false};
    bool relative = false;
    ShotMotion::Translation translation;
    std::atomic<const char*> relativeIssue{nullptr};
    std::atomic<unsigned> skipped{0};
    double elapsed = 0;
    double hold = 0;
    unsigned mode = 0;
    float speed = 1, lead = 0;
    bool backwards = false;
    uint64_t turns = 0;
    std::atomic<float> remaining{0};
    unsigned playbackFrames = 0;
    unsigned playbackId = 0;
    float requestedEnd = 0;
    std::chrono::steady_clock::time_point started{};
    void StopLocked(const char* reason);

public:
    explicit Timeline(FreeCamera& camera) : freeCamera(camera) {}
    bool Update(GameData::GameRend* rend, float dt, uintptr_t worldPointer = 0, const GameData::ChrIns* player = nullptr);
    enum class Repeat : unsigned { Once, Loop, PingPong, Reverse };
    bool Configure(Repeat repeat, float rate, float holdSeconds);
    Repeat PlaybackMode() const { return Repeat(mode); }
    float Rate() const { return speed; }
    float Lead() const { return lead; }
    float Remaining() const { return remaining.load(); }
    bool SetRelative(bool enabled);
    bool Relative() const { return relative; }
    const char* RelativeIssue() const { return relativeIssue.load(); }
    void Deactivate();
    bool Play(const char* source = "api");
    void StopPlay(const char* reason = "api");
    bool IsPlaying() const { return playing.load(); }
    float GetTime() const { return time.load(); }
    void SetTime(float value);
    float GetMaxTime() const { return editor.duration; }
    bool SetMaxTime(float value);
    bool SetMotion(bool constantSpeed, Ease ease);

    const Sequence& Document() const { return editor; }
    bool Replace(Sequence document);
    uint64_t Generation() const { return generation; }
    uint64_t Revision() const {
        return revision + editor.position.Revision() + editor.rotation.Revision() + editor.fov.Revision();
    }
    bool SyncEditor();
    void Preview(float3 position);
    void Preview(float fov);
    bool AddAllKeyframes(float time);
    void SelectAllKeyframes();
    void DeleteSelectedKeyframes();

    Track<float>& GetFovTrack() { return editor.fov; }
    Track<float3>& GetPosTrack() { return editor.position; }
    Track<Quaternion>& GetRotTrack() { return editor.rotation; }
};
