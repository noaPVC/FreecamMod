#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include "core/game_data/game_data.h"

// Only nonzero values actually suppressed by this mod need recovery.
class SettingsBackup {
public:
    void Initialize(const std::filesystem::path& directory);
    void Request(bool hideHud, bool disableAA, bool disableBlur);
    bool HasWork() const { return work || delay || checkCleanup || job.load() != Job::Idle; }
    void Update(GameData::OptionData* options, GameData::Window* window);
    // Called by the existing mod worker. Never touches live game state.
    void Pump();
    void Shutdown();

private:
    using Values = std::array<uint8_t, 3>;
    using Clock = std::chrono::steady_clock;
    enum class Result { Committed, Transient, Permanent };
    enum class Job { Idle, Queued, Writing, Complete };
    std::filesystem::path path, temp;
    // Retired recoveries are removed from saved immediately, even if disk cleanup fails.
    Values saved{}, disk{}, pending{};
    unsigned requested = 0, work = 0, waiting = 0;
    bool available = false, checkCleanup = false;
    unsigned attempts = 0, delay = 0, retryMask = 0;
    Clock::time_point retryStart{};
    std::atomic<Job> job{Job::Idle};
    Values jobValues{};
    Result jobResult{};
    Result Store(const Values& values) const;
    void Schedule();
    void EndRetry(const char* outcome);
};
