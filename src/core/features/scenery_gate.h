#pragma once
#include "core/features/scenery_coverage.h"
#include "core/features/resource_budget.h"
#include "utils/debug.h"
#include "hook/grid_stream.h"
#include <atomic>
#include <chrono>
#include <algorithm>
#include <bit>

// Experimental graphics gate for a generated overlay. Never changes an engine mask.
namespace SceneryGate {
using Clock = std::chrono::steady_clock;
inline uint64_t Now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}
enum class Mode : unsigned { Follow, Hide, Pass };
constexpr unsigned Limit = 8;
constexpr uint64_t Expiry = 250;
struct Shape {
    uint32_t indices{}, vertices{}, stride{};
    static constexpr unsigned Align16(unsigned bytes) { return (bytes + 15u) & ~15u; }
    // A single mesh may bind the whole allocation for its index view and
    // the aligned tail for slot zero. Require a common end, including padding.
    // Products are bounded by Profile::Load. Never accept arbitrary larger views.
    bool Packed(unsigned ib, unsigned width, unsigned vb, unsigned step, uint64_t delta) const {
        if (width != 2 || step != stride) return false;
        const auto start = Align16(indices * width);
        const auto tail = Align16(vertices * stride);
        return ib == start + tail && vb == tail && delta == start;
    }
    bool Index(unsigned bytes, unsigned width) const {
        return (width == 2 || width == 4) && bytes == indices * width;
    }
    bool Vertex(unsigned bytes, unsigned step) const {
        return step == stride && bytes == vertices * stride;
    }
};
// A field inventory hit does not say which terrain mesh reached DirectX.
// Compare only three known single-mesh layouts, never suppress or replace them.
struct TerrainProbe {
    Flight::Block tile{};
    std::array<Shape,3> layouts{};
    std::atomic<uint64_t> stamp{},samples{},rejected{},expired{};
    std::atomic<uint64_t> matches[3]{};
    bool Load(const std::filesystem::path& path) {
        tile={};
        std::ifstream in(path,std::ios::binary|std::ios::ate);
        if (!in || in.tellg()<=0 || in.tellg()>512) return false;
        in.seekg(0);
        in.imbue(std::locale::classic());
        std::string magic;
        unsigned area,x,z;
        if (!(in>>magic>>area>>x>>z) || magic!="FCTERRAIN1" || area!=60 ||
            x<32 || x>=64 || z<28 || z>=64) return false;
        unsigned prior=3000001;
        for (auto& p:layouts) {
            if (!(in>>p.indices>>p.vertices>>p.stride) || p.indices>=prior || p.indices<3000 ||
                p.indices%3 || p.vertices<3 || p.vertices>=65535 ||
                p.stride<12 || p.stride>128 || p.stride%4) return false;
            prior=p.indices;
        }
        in>>std::ws;
        if (!in.eof()) return false;
        tile={60,uint8_t(x),uint8_t(z),0};
        return true;
    }
    void Sample(const Flight::Observation& s,uint64_t ms) {
        if (!tile.area) return;
        const bool active=!s.readFailed && s.mapStatus==Flight::MapStatus::Estimated &&
            s.cameraTile==tile && s.playerBlock && s.playerBlock->area==tile.area && s.camera && s.player;
        if (active) ++samples;
        stamp=active?ms:0;
    }
    void Report(const char* source) const {
        if (!tile.area) return;
        const auto ms=stamp.load();
        LOG_INFO("terrain.draw source=%s tile=m60_%02u_%02u_00 active=%d samples=%llu small=%llu medium=%llu large=%llu rejected=%llu expired=%llu",
            source,unsigned(tile.x),unsigned(tile.z),int(ms && Now()-ms<=Expiry),samples.load(),
            matches[0].load(),matches[1].load(),matches[2].load(),rejected.load(),expired.load());
    }
};

// Optional, read-only survey of shared architecture models at the terrain
// probe's tile. A match counts a submission, not a particular placement or
// a visible pixel. The table is built before installing the draw callbacks.
struct ArchitectureProbe {
    static constexpr unsigned Families=8, Levels=3, Capacity=384, Buckets=2048;
    struct Row { Coverage::Key key{}; unsigned slot{}; };
    std::array<Row,Capacity> rows{};
    std::array<bool,Buckets> possible{};
    std::atomic<uint64_t> counts[Families*Levels]{};
    std::atomic<uint64_t> rejected{}, expired{}, batched{};
    unsigned size{};
    bool Load(const std::filesystem::path& path, Flight::Block tile) {
        size=0;
        possible.fill(false);
        std::ifstream in(path,std::ios::binary|std::ios::ate);
        if (!in || in.tellg()<=0 || in.tellg()>32768 || !tile.area) return false;
        in.seekg(0);
        in.imbue(std::locale::classic());
        std::string magic;
        unsigned area,x,z,n;
        if (!(in>>magic>>area>>x>>z>>n) || magic!="FCARCH1" || area!=tile.area ||
            x!=tile.x || z!=tile.z || !n || n>Capacity) return false;
        for(unsigned i=0;i<n;++i) {
            auto& [key,slot]=rows[i];
            auto& [indices,ib,vb,stride]=key;
            if (!(in>>slot>>indices>>ib>>vb>>stride) || slot>=Families*Levels ||
                indices<240 || indices>3000000 || indices%3 || ib>268435456 || ib<=vb ||
                vb<3*stride || stride<12 || stride>128 || stride%4 || ib%16 || vb%16 ||
                ib-vb<indices*2 || (i && !(rows[i-1].key<key))) return false;
            possible[indices%Buckets]=true;
        }
        in>>std::ws;
        if(!in.eof()) return false;
        size=n;
        return true;
    }
    bool Possible(unsigned count) const { return size && possible[count%Buckets]; }
    void Observe(Coverage::Key key,unsigned instances,bool valid,bool stale) {
        auto it=std::lower_bound(rows.begin(),rows.begin()+size,key,
            [](const Row& row,const Coverage::Key& k){ return row.key<k; });
        if (stale) ++expired;
        else if (!valid || !instances || it==rows.begin()+size || it->key!=key) ++rejected;
        else {
            if (instances>1) ++batched;
            ++counts[it->slot];
        }
    }
    void Report(const char* source) const {
        if (!size) return;
        LOG_INFO("architecture.draw source=%s layouts=%u rejected=%llu expired=%llu batched=%llu "
            "a=%llu/%llu/%llu b=%llu/%llu/%llu c=%llu/%llu/%llu d=%llu/%llu/%llu "
            "e=%llu/%llu/%llu f=%llu/%llu/%llu g=%llu/%llu/%llu h=%llu/%llu/%llu",
            source,size,rejected.load(),expired.load(),batched.load(),
            counts[0].load(),counts[1].load(),counts[2].load(),counts[3].load(),counts[4].load(),counts[5].load(),
            counts[6].load(),counts[7].load(),counts[8].load(),counts[9].load(),counts[10].load(),counts[11].load(),
            counts[12].load(),counts[13].load(),counts[14].load(),counts[15].load(),counts[16].load(),counts[17].load(),
            counts[18].load(),counts[19].load(),counts[20].load(),counts[21].load(),counts[22].load(),counts[23].load());
    }
};

struct Profile {
    Flight::Scenery scene;
    std::array<Shape, Limit> parts{};
    float3 anchor{};
    float radius{};
    unsigned count{};
    bool Load(const std::filesystem::path& dir) {
        count = 0;
        if (!scene.Load(dir / "scenery.txt") || scene.Size() > Limit ||
            !Flight::DungeonFrame(scene.Map())) return false;
        std::ifstream in(dir / "dynamic.txt", std::ios::binary | std::ios::ate);
        if (!in || in.tellg() <= 0 || in.tellg() > 2048) return false;
        in.seekg(0);
        in.imbue(std::locale::classic());
        std::string magic;
        unsigned group, n;
        if (!(in >> magic >> group >> n >> anchor.x >> anchor.y >> anchor.z >> radius) ||
            magic != "FCGATE1" || group != scene.Group() || n != scene.Size() ||
            !(anchor.lengthSquared() < 1.e8f && radius > 0 && radius <= 8)) return false;
        for (unsigned i = 0; i < n; ++i) {
            std::string name;
            auto& p = parts[i];
            if (!(in >> name >> p.indices >> p.vertices >> p.stride) || name != scene.Name(i) ||
                p.indices < 9000 || p.indices > 3000000 || p.indices % 3 || p.vertices < 3 ||
                p.vertices >= 65535 || p.stride < 12 || p.stride > 128 || p.stride % 4) return false;
            for (unsigned j = 0; j < i; ++j) if (parts[j].indices == p.indices) return false;
        }
        in >> std::ws;
        if (!in.eof()) return false;
        count = n;
        return true;
    }
};

enum class Reason : uint8_t { Idle, Camera, Data, Area, Old };
struct Snapshot {
    Reason reason{};
    unsigned visible{};
    bool Valid() const { return reason == Reason::Camera; }
};
inline const char* Label(Reason r) {
    switch (r) {
        case Reason::Camera: return "Tracking";
        case Reason::Area: return "Outside test area";
        case Reason::Data: return "Waiting for map and camera";
        case Reason::Old: return "Stale camera";
        default: return "Camera off";
    }
}

struct Gate {
    Profile profile;
    Coverage coverage;
    TerrainProbe terrain;
    ArchitectureProbe architecture;
    std::atomic<bool> ready{}, configured{};
    std::atomic<Mode> mode{Mode::Follow};
    std::atomic<unsigned> range{350};
    std::atomic<uint64_t> checked{}, matched{}, hidden{}, expired{}, collisions{}, resets{};
    std::atomic<uint64_t> updates{}, rejected{}, changes{}, micros{}, peak{};
    std::atomic<unsigned> rejectedFlags{}, lastWidth{}, lastSeparation{};
    std::atomic<uint64_t> packed{}, separate{};
    std::atomic<unsigned> lastIndexBytes{}, lastVertexBytes{}, lastStride{};
    // Time, reason and requested bits must reach the render thread as one transaction.
    std::atomic<uint64_t> frame{};
    uint64_t previous{}; // single camera producer
    float3 origin{};
    unsigned lastRange{};
    std::atomic<bool> restart{true};

    void Publish(uint64_t ms, Reason r, unsigned mask = 0) {
        const auto value = (ms << 16) | (uint64_t(r) << 8) | (mask & 255);
        if ((frame.exchange(value) ^ value) & 65535) ++changes;
    }
    Snapshot Read(uint64_t now) const {
        const auto v = frame.load();
        const auto r = Reason((v >> 8) & 255);
        if (r == Reason::Camera && now - (v >> 16) > Expiry) return {Reason::Old};
        return {r, unsigned(v & 255)};
    }
    void StopCamera() {
        restart = true;
        terrain.stamp=0;
        coverage.Stop();
#ifdef FREECAM_GRID
        Grid::Stop();
#endif

        Publish(0, Reason::Idle);
    }
    void Sample(const Flight::Observation& s, uint64_t ms) {
        ++updates;
        terrain.Sample(s,ms);
        if (coverage.Enabled()) {
            const unsigned meters=SceneryBudget::control.Range(range.load(),ms);
            const auto prior=coverage.token.load();
            const bool reset=restart.exchange(false) || ms-previous>Expiry || lastRange!=meters ||
                (s.origin && (origin-*s.origin).lengthSquared()>.25f);
            const auto result=coverage.Sample(s,ms,meters,reset);
            if ((prior&65535)!=(coverage.token.load()&65535)) ++changes;
            previous=ms; lastRange=meters;
            if (s.origin) origin=*s.origin;
            return Publish(ms,result==1?Reason::Camera:result==2?Reason::Area:Reason::Data);
        }
        if (!s.origin || !s.player || !s.camera || s.readFailed ||
            (s.mapStatus != Flight::MapStatus::Haligtree && s.mapStatus != Flight::MapStatus::Dungeon) ||
            s.playerBlock != profile.scene.Map()) {
            restart = true;
            return Publish(ms, Reason::Data);
        }
        // Only the surveyed source region may suppress extra draws. Unknown native
        // visibility elsewhere must pass through, including every other map.
        if (!((*s.origin + *s.player - profile.anchor).lengthSquared() <= profile.radius * profile.radius)) {
            restart = true;
            return Publish(ms, Reason::Area);
        }
        const unsigned meters = SceneryBudget::control.Range(range.load(),ms);
        if (restart.exchange(false) || ms - previous > Expiry || lastRange != meters ||
            (origin - *s.origin).lengthSquared() > .25f) profile.scene.Reset();
        previous = ms;
        lastRange = meters;
        origin = *s.origin;
        auto requested = profile.scene.Update(s, 1, double(ms) / 1000., float(meters));
        if (!requested) return Publish(ms, Reason::Data);
        Publish(ms, Reason::Camera, *requested);
    }
    void Update(const GameData::Camera* camera, const GameData::ChrIns* player, uintptr_t world) {
        if (!ready) return;
        const auto start = Clock::now();
        auto s = Flight::Observe(Flight::Build::Ww2720, camera, player, world);
#ifdef FREECAM_GRID
        Grid::Sample(s);
#endif
        Sample(s, Now());
        auto us = uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
        micros += us;
        if (us > peak.load()) peak = us;
    }
    bool Suppress(unsigned bit, uint64_t ms) {
        ++matched;
        if (!ready.load()) return false;
        const auto state = Read(ms);
        if (!state.Valid()) {
            if (state.reason == Reason::Old) ++expired;
            return false;
        }
        const auto m = mode.load();
        if (m == Mode::Pass || (m == Mode::Follow && (state.visible & bit))) return false;
        ++hidden;
        return true;
    }
    void Report(const char* source) const {
        terrain.Report(source);
        architecture.Report(source);
        const auto s = Read(Now());
        const auto n = updates.load();
        if (coverage.Enabled()) {
            LOG_INFO("coverage.work source=%s scans=%llu reused=%llu effective_m=%u",source,
                coverage.scans.load(),coverage.reused.load(),SceneryBudget::control.Range(range.load(),Now()));
            auto* area=coverage.Active(coverage.token.load());
            auto id=area?area->block:Flight::Block{};
            LOG_INFO("coverage.state source=%s map=m%02u_%02u_%02u_%02u expanded=%u assets=%u models=%zu requested=%u layouts=%zu",
                source,unsigned(id.area),unsigned(id.x),unsigned(id.z),unsigned(id.variant),
                area?area->expanded:0u,area?area->assets:0u,area?area->parts.size():size_t(0),
                coverage.wanted.load(),area?area->draws.size():size_t(0));
            if (area) {
                unsigned active=0, shown=0;
                for (unsigned i=0;i<area->parts.size();++i) {
                    auto& c=area->counters[i];
                    if (!c.submitted.load()) continue;
                    ++active;
                    if (shown>=6) continue;
                    ++shown;
                    LOG_INFO("coverage.model source=%s slot=%u matched=%llu hidden=%llu",source,i,c.submitted.load(),c.filtered.load());
                }
                LOG_INFO("coverage.summary source=%s observed=%u omitted=%u",source,active,active-shown);
            }
        }
        LOG_INFO("dynamic.stats source=%s ready=%d reason=%u request=%u mode=%u range_m=%u samples=%llu "
            "changes=%llu mean_us=%.2f peak_us=%llu resets=%llu candidates=%llu matched=%llu hidden=%llu "
            "stale=%llu rejected=%llu flags=%u dropped=%llu ib_bytes=%u vb_bytes=%u stride=%u",
            source, int(ready.load()), unsigned(s.reason), s.visible, unsigned(mode.load()), range.load(), n,
            changes.load(), n ? double(micros.load()) / n : 0., peak.load(), resets.load(), checked.load(),
            matched.load(), hidden.load(), expired.load(), rejected.load(), rejectedFlags.load(), collisions.load(),
            lastIndexBytes.load(), lastVertexBytes.load(), lastStride.load());
        if (checked.load()) LOG_INFO("dynamic.layout source=%s packed16=%llu separate=%llu width=%u offset_bytes=%u",
            source, packed.load(), separate.load(), lastWidth.load(), lastSeparation.load());
    }
    void Pump() const {
        if (!configured) return;
        static uint64_t next{}, last{}, lastMatches{};
        auto ms = Now();
        auto n = changes.load();
        if (ms < next && last == n && (lastMatches || !matched.load())) return;
        Report(last != n ? "transition" : "periodic");
        last = n;
        lastMatches = matched.load();
        next = ms + 10000;
    }
};
inline Gate gate;
}
