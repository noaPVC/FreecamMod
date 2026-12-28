#pragma once
#include "core/timeline/track.h"
#include <string>
#include <string_view>

enum class Ease { Linear, In, Out, Smooth };

struct Sequence {
    float duration = 30;
    bool constantSpeed = false;
    Ease ease = Ease::Linear;
    Track<float3> position;
    Track<Quaternion> rotation;
    Track<float> fov;

    float LastTime() const {
        return std::max({position.GetLastKeyframeTime(), rotation.GetLastKeyframeTime(), fov.GetLastKeyframeTime()});
    }
    size_t Count() const {
        return position.GetKeyframes().size() + rotation.GetKeyframes().size() + fov.GetKeyframes().size();
    }
    bool Valid() const;
};

namespace Fcseq {
constexpr size_t MaxBytes = 8 * 1024 * 1024;
constexpr size_t MaxName = 40;
bool SafeName(std::string_view name);
bool Parse(std::string_view bytes, Sequence& output, std::string& error);
bool Encode(const Sequence& sequence, std::string& bytes);
}
