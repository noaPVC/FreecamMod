#pragma once
#include "core/game_data/field_area.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>

namespace CaptureProjection {
struct Control {
    std::atomic<bool> supported{}, fit{}, closeUp{};
    // One coherent snapshot across the Present and camera threads. Width
    // needs 14 bits (8192 inclusive), height 13. Expire stale observations.
    std::atomic<uint64_t> buffer{};
    static uint64_t Now() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void Observe(unsigned w,unsigned h,uint64_t ms) {
        buffer=w && h && w<=8192 && h<=4320 ? (ms<<27)|(uint64_t(w)<<13)|h : 0;
    }
    float Ratio(uint64_t ms) const {
        const auto v=buffer.load(), stamp=v>>27;
        if (!v || ms<stamp || ms-stamp>1500) return 0.f;
        return float((v>>13)&16383)/float(v&8191);
    }
    std::atomic<unsigned> applied{}, rejected{};

    // Run after saving the unmodified shot. The next camera update restores
    // that saved state before reading any inputs or recording a key.
    bool Apply(GameData::Camera& debug) {
        const float aspect=fit ? Ratio(Now()) : 0;
        const bool closeShot=closeUp;
        if (!supported || (!aspect && !closeShot)) return false;
        static_assert(offsetof(GameData::Camera,pad3)==0x54);
        struct Lens { float aspect, nearPlane; } lens;
        static_assert(sizeof(lens)==sizeof(debug.pad3));
        std::memcpy(&lens,debug.pad3,sizeof(lens));
        if (!(lens.aspect>=.1f && lens.aspect<=16 && lens.nearPlane>0 &&
              lens.nearPlane<debug.renderDistance && (aspect==0 || (aspect>=.5f && aspect<=4)))) {
            ++rejected;
            return false;
        }
        if (aspect) lens.aspect=aspect;
        if (closeShot && lens.nearPlane>.02f) lens.nearPlane=.02f;
        std::memcpy(debug.pad3,&lens,sizeof(lens));
        ++applied;
        return true;
    }
};
inline Control control;
}
