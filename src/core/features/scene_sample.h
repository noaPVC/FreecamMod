#pragma once
#include <chrono>
#include <cstdint>
#include <optional>

namespace Flight {
// A label for the operator's observation, never a renderer verdict.
enum class Topic : unsigned { Scenery, Detail, Occlusion, Lighting, Effects, Count };
struct Labels {
    const char* title;
    const char* first;
    const char* second;
    const char* firstEvent;
    const char* secondEvent;
};
inline constexpr Labels topics[] = {
    {"Scenery", "Mark missing", "Mark returned", "missing", "returned"},
    {"Detail", "Low detail", "High detail", "low_detail", "high_detail"},
    {"Occlusion", "Obscured", "Revealed", "obscured", "revealed"},
    {"Lighting", "Light A", "Light B", "light_a", "light_b"},
    {"Effects", "Effect A", "Effect B", "effect_a", "effect_b"}
};
static_assert(sizeof(topics) / sizeof(Labels) == unsigned(Topic::Count));

struct Day {
    bool available{}, cycling{};
    int step{}; // Raw request to the existing cycle control, not a game clock.
};
struct Timing {
    unsigned run{};
    float time{}, end{};
    std::optional<float> position, rotation, lens; // Eased inputs, before arc-length mapping.
    bool constantSpeed{};
};
struct Actors {
    unsigned priorityCount{}, nearBudget{}, farBudget{};
};
enum class Feed { Standard, Disconnected, Paused, NoPose, Sent };
inline const char* FeedName(Feed f) {
    switch (f) {
        case Feed::Standard: return "standard_build";
        case Feed::Disconnected: return "disconnected";
        case Feed::Paused: return "paused";
        case Feed::NoPose: return "no_pose";
        case Feed::Sent: return "sent";
    }
    return "unknown";
}
struct LinkState {
    Feed feed{};
    unsigned exports{}; // Capability mask, never an acknowledgement by ReShade.
};
struct Budget {
    uint64_t used{}, limit{};
    unsigned ageMs{};
};
struct Surface {
    unsigned width{}, height{}, format{};
    std::optional<Budget> local;
    LinkState link;
};
enum class Probe { Off, Waiting, Pending, Ready, Unsupported, Failed };
inline const char* ProbeName(Probe state) {
    switch (state) {
        case Probe::Off: return "off";
        case Probe::Waiting: return "interval";
        case Probe::Pending: return "pending";
        case Probe::Ready: return "ready";
        case Probe::Unsupported: return "unsupported";
        case Probe::Failed: return "failed";
    }
    return "unknown";
}
struct Statistics {
    float red{}, green{}, blue{}, luma{}, contrast{}, edges{};
};
struct RenderSample {
    Surface surface{};
    unsigned number{};
    double elapsed{}, gapMs{};
    Probe probe{};
    Statistics stats{};
};
struct Ticket {
    unsigned capture{}, sample{}, present{};
    explicit operator bool() const { return capture != 0; }
};
}
