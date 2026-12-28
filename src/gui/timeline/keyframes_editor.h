#pragma once
#include "gui/timeline/timeline_config.h"
#include "core/timeline/track.h"

template<class T>
struct KeyframesEditor {
    static bool Move(Track<T>& track, float delta, float duration, const TimelineConfig& cfg) {
        return track.MoveSelected(duration, [&](float time) {
            const float target = time + delta / cfg.pixels_per_second;
            return std::clamp(cfg.SnapTimeToGrid(target), 0.f, duration);
        });
    }
};
