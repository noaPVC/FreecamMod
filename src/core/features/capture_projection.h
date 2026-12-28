#pragma once
#include "core/game_data/field_area.h"
#include <atomic>
#include <cstring>

namespace CaptureProjection {
struct Control {
    std::atomic<bool> supported{}, fit{}, closeUp{};
    std::atomic<float> confirmedAspect{};
    std::atomic<unsigned> applied{}, rejected{};

    // Run after saving the unmodified shot. The next camera update restores
    // that saved state before reading any inputs or recording a key.
    bool Apply(GameData::Camera& debug) {
        const float aspect=fit ? confirmedAspect.load() : 0;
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
