#pragma once
#include <atomic>
#include <array>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <optional>
#include <vector>

#include "core/features/flight_observation.h"
#include "core/features/scenery.h"

class FlightTrace {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr size_t Capacity = 18000;
    static constexpr size_t MarkCapacity = 256;
    enum class Event { Toggle, Missing, Returned };
    struct Marker {
        size_t sample{};
        double seconds{};
        Event event{};
        bool key{};
        Flight::Topic topic{};
    };
    explicit FlightTrace(Flight::Build (*detect)() = nullptr) : detectBuild(detect) {}

    struct Flags {
        bool locked, gameFrozen, playerFrozen, entitiesFrozen;
        bool timeline, recording, replay, interpolating;
        Flight::Day day{};
        Flight::Timing timing{};
    };

    struct Sample : Flight::Observation {
        double seconds{};
        Flags flags{};
        unsigned segment{};
        unsigned firstMark{}, marks{}, reference{}; // Marker IDs start at 1.
        Flight::RenderSample render{};
        std::optional<uint32_t> sceneryMask;
    };
    struct Comparison {
        std::optional<float> position, angleDegrees, fovDegrees, distance, farPlane;
        bool freezeChanged{};
    };
    struct Summary {
        std::optional<float> peakHorizontal, peakDistance;
        size_t blocks{}, tiles{}, segments{}, readFailures{}, estimates{}, missingBasis{}, missingDistance{};
        size_t transitions{}, suppressed{}, rejected{};
        uint32_t sceneryUnion{};
        unsigned sceneryChanges{}, sceneryMissing{}, sceneryHits{}, sceneryPieces{}, sceneryGroup{};
        size_t haligtree{}, separateTiles{}, outsideGrid{};
        int maxTileX{}, maxTileZ{};
        double totalUs{}, maxUs{};
        size_t actors{}, actorFailures{}, actorChanges{}, projection{}, cycleChanges{}, daySamples{}, timed{};
        unsigned presents{}, paired{}, repeats{}, slow{}, budgetSamples{}, feedChanges{};
        unsigned requested{}, measured{}, failed{}, unsupported{};
        double maxPresentGap{}, probeTotalUs{}, probeMaxUs{};
    };

    struct Snapshot {
        bool capturing = false;
        bool exporting = false;
        size_t count = 0;
        size_t dropped = 0;
        Sample last{};
        std::string message;
        Summary summary{};
        size_t marks{};
        Marker lastMark{};
        unsigned reference{};
        Sample markedView{};
        Comparison change{};
        bool pinned = false;
        Flight::Build build{};
        Flight::Topic topic{};
        bool second{}, measure{};
        Flight::RenderSample latestRender{}, latestMeasurement{};
    };

    bool LoadScenery(const std::filesystem::path& path);
    bool Start(bool measureCenter = false);
    void Stop(const char* reason = "menu");
    bool IsCapturing() const { return capturing.load(); }
    void Record(const GameData::Camera* camera, const GameData::ChrIns* player,
                Flags flags, Clock::time_point now = Clock::now(), uintptr_t worldPointer = 0);
    Snapshot GetSnapshot() const;
    bool Mark(Event event = Event::Toggle, Clock::time_point now = Clock::now());
    void SelectTopic(Flight::Topic selected);
    unsigned CaptureId() const { return capturing ? captureId.load() : 0; }
    Flight::Ticket Present(unsigned capture, const Flight::Surface& surface, Clock::time_point now = Clock::now());
    void Complete(Flight::Ticket ticket, Flight::Probe status, Flight::Statistics stats = {}, double cpuUs = 0);
    void PinReference(bool pin);
    static Comparison Compare(const Sample& current, const Sample& reference);

    bool RequestExport();
    bool ExportRequested() const { return exportRequested.load(); }
    void ExportPending(const std::filesystem::path& directory);

private:
    void Finish(const char* reason);
    void TrackSample(Sample& sample);
    Flight::Build (*detectBuild)();
    Flight::Build build{};
    mutable std::mutex mutex;
    std::vector<Sample> samples;
    std::vector<Marker> markers;
    Flight::Scenery scenery{};
    Summary summary{};
    unsigned reference = 0;
    bool pinned = false;
    size_t previousDrops = 0;
    float3 segmentOrigin{};
    Clock::time_point start{};
    std::atomic<bool> capturing{false};
    std::atomic<unsigned> captureId{0}, renderDrops{0};
    bool measure = false;
    Flight::Topic topic{};
    std::array<bool, unsigned(Flight::Topic::Count)> second{};
    Clock::time_point lastPresent{}, nextMeasure{};
    Flight::RenderSample latestRender{}, latestMeasurement{};
    std::atomic<size_t> dropped{0};
    size_t missingCamera = 0, missingPlayer = 0, missingLens = 0;
    double maxGap = 0;
    bool clockWarning = false;
    std::atomic<bool> exportRequested{false};
    bool exporting = false;
    std::string message;
};
