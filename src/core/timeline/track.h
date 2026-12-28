#pragma once
#include "core/timeline/keyframe.h"
#include "core/timeline/interpolation.h"
#include <algorithm>
#include <vector>

namespace SequenceLimits {
constexpr size_t Keys = 18000;
constexpr float Duration = 3600;
constexpr float MinFov = 0.000126f, MaxFov = 3.13f;
inline bool Valid(float fov) { return fov >= MinFov && fov <= MaxFov; }
inline bool Valid(float3 p) {
    return std::abs(p.x) <= 1e6f && std::abs(p.y) <= 1e6f && std::abs(p.z) <= 1e6f;
}
inline bool Valid(Quaternion q) { return std::abs(q.length() - 1) <= 0.001f; }
}

template<typename T>
class Track {
    std::vector<Keyframe<T>> keys;
    InterpolationType mode = InterpolationType::CatmullRom;
    uint64_t revision = 0;
    T data{}; // Last camera snapshot on the editor thread only.

public:
    const auto& GetKeyframes() const { return keys; }
    float GetLastKeyframeTime() const { return keys.empty() ? 0 : keys.back().time; }
    uint64_t Revision() const { return revision; }
    T GetData() const { return data; }
    void SetData(T value) { data = value; }
    InterpolationType GetInterpolationType() const { return mode; }
    void SetInterpolationType(InterpolationType value) {
        if (mode != value) { mode = value; ++revision; }
    }

    bool CanAdd(float time, T value) const {
        if (!(time >= 0 && time <= SequenceLimits::Duration && SequenceLimits::Valid(value))) return false;
        const auto i = std::lower_bound(keys.begin(), keys.end(), time, [](auto& k, float t) { return k.time < t; });
        return keys.size() < SequenceLimits::Keys || (i != keys.end() && i->time == time);
    }
    bool AddKeyframe(Keyframe<T> key) {
        if (!CanAdd(key.time, key.data)) return false;
        auto i = std::lower_bound(keys.begin(), keys.end(), key.time, [](auto& k, float t) { return k.time < t; });
        if (i != keys.end() && i->time == key.time) {
            if (i->data == key.data) return true;
            i->data = key.data;
        } else keys.insert(i, key);
        ++revision;
        return true;
    }
    bool AddKeyframe(float time) { return AddKeyframe({data, time}); }
    void Select(size_t index, bool selected) { keys[index].is_selected = selected; }
    void SelectAll(bool selected = true) { for (auto& k : keys) k.is_selected = selected; }
    void DeleteSelectedKeyframes() {
        if (std::erase_if(keys, [](auto& k) { return k.is_selected; })) ++revision;
    }
    template<class Retiming>
    bool MoveSelected(float duration, Retiming retime) {
        auto moved = keys;
        bool changed = false;
        for (auto& k : moved) if (k.is_selected) {
            const float t = retime(k.time);
            if (!(t >= 0 && t <= duration)) return false;
            changed |= t != k.time;
            k.time = t;
        }
        if (!changed) return true;
        std::sort(moved.begin(), moved.end(), [](auto& a, auto& b) { return a.time < b.time; });
        for (size_t i = 1; i < moved.size(); ++i)
            if (moved[i-1].time >= moved[i].time) return false;
        keys.swap(moved);
        ++revision;
        return true;
    }

    T Segment(size_t i, float t) const {
        auto a = keys[i].data, b = keys[i + 1].data;
        if constexpr (std::is_same_v<T, Quaternion>) {
            a = a.normalized();
            b = b.normalized();
        }
        if (a == b) return a; // A held segment must not curve away and back.
        if (mode == InterpolationType::Linear) return LinearInterpolation<T>::Evaluate(a, b, t);
        return CatmullRomInterpolation<T>::Evaluate(keys[i ? i - 1 : 0].data, a, b,
            keys[std::min(i + 2, keys.size() - 1)].data, t);
    }
    T Evaluate(float t) const {
        if (keys.empty()) return data;
        if (t <= keys.front().time) return keys.front().data;
        if (t >= keys.back().time) return keys.back().data;
        auto next = std::upper_bound(keys.begin(), keys.end(), t, [](float t, auto& k) { return t < k.time; });
        const auto& prev = *(next - 1);
        return Segment(next - keys.begin() - 1, (t - prev.time) / (next->time - prev.time));
    }
};
