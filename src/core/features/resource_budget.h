#pragma once
#include "core/features/scene_sample.h"
#include "utils/debug.h"
#include <algorithm>
#include <atomic>

namespace SceneryBudget {
using Clock = std::chrono::steady_clock;
inline uint64_t Now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}
enum Level : unsigned { Normal, Reduced, Critical, Unknown };
inline const char* Label(Level v) {
    switch (v) {
    case Normal: return "Normal";
    case Reduced: return "Reduced range";
    case Critical: return "High pressure";
    default: return "Waiting for GPU budget";
    }
}

struct Controller {
    // Configure and Observe run on Present. Camera and field threads only read
    // the combined timestamp and decision, never the driver's mutable objects.
    std::atomic<bool> enabled{};
    std::atomic<uint64_t> decision{};
    uint64_t start{}, last{}, windows{}, changes{};
    unsigned slow{}, slowMs{}, frames{}, recovery{}, bad{}, percent{};
    Level level=Unknown;
    void Configure(bool on) {
        enabled=false;
        decision=0;
        level=Unknown;
        start=last=slow=slowMs=frames=recovery=bad=percent=0;
        enabled=on;
        LOG_INFO("scenery.budget source=menu enabled=%d windows=%llu changes=%llu",int(on),windows,changes);
    }
    Level Read(uint64_t ms) const {
        if (!enabled) return Normal;
        const auto v=decision.load();
        const auto stamp=v>>2;
        return v && (ms<=stamp ? stamp-ms<=50 : ms-stamp<=1500) ? Level(v&3) : Unknown;
    }
    bool BlockStream() const {
        if (!enabled) return false;
        return Read(Now())>=Critical;
    }
    unsigned Range(unsigned requested,uint64_t ms) const {
        const auto v=Read(ms);
        if (v==Normal) return requested;
        const unsigned scale=v==Critical?50:75;
        return (std::min)(requested,(std::max)(25u,requested*scale/100));
    }
    void Observe(uint64_t ms,const std::optional<Flight::Budget>& local) {
        if (!enabled) return;
        // A suspension is not a long sequence of missed frames.
        if (!last || ms<last || ms-last>1500) {
            start=last=ms;
            frames=slow=slowMs=bad=recovery=0;
            decision=0;
            level=Unknown;
            return;
        }
        ++frames;
        // Weight long stalls by elapsed time too. A single 300 ms stall
        // amongst twelve on-time frames consumes most of a 500 ms window.
        if (ms-last>=40) {
            ++slow;
            slowMs+=unsigned(ms-last);
        }
        last=ms;
        if (ms-start<500) return;
        ++windows;
        const bool valid=local && local->limit && local->ageMs<=750;
        percent=valid?unsigned((std::min)(100.,100.*local->used/local->limit)):0;
        bad=(slow*4>=frames || slowMs*2>=ms-start)?(std::min)(bad+1,8u):0;
        const auto prior=level;
        // Throttle quickly. Wait for 3 seconds of headroom before restoring
        // each step, so a single tile crossing cannot oscillate the range.
        if (!valid) level=Unknown;
        else if (percent>=95 || bad>=6) level=Critical;
        else if (level==Unknown) level=percent>=85 ? Reduced : Normal;
        else if (level==Normal && (percent>=85 || bad>=2)) level=Reduced;
        else if (level!=Normal && percent<(level==Critical?90u:78u) && slow*10<frames && slowMs*4<ms-start) {
            if (++recovery>=6) level=level==Critical?Reduced:Normal;
        } else recovery=0;
        if (prior!=level) { ++changes; recovery=0; }
        decision=(ms<<2)|level;
        if (prior!=level || windows%20==1)
            LOG_INFO("scenery.budget source=present window_ms=%llu frames=%u slow_40ms=%u slow_ms=%u available=%d used_pct=%u level=%u changes=%llu",
                ms-start,frames,slow,slowMs,int(valid),percent,unsigned(level),changes);
        frames=slow=slowMs=0;
        start=ms;
    }
};
inline Controller control;
}
