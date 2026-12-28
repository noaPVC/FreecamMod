#pragma once
#include "core/timeline/sequence.h"

// Immutable once published. Curves are parameterized by segment and fraction,
// avoiding loss of precision between tightly spaced keys at long durations.
class SequenceMotion {
    struct Run { size_t first, last; };
    std::vector<Run> runs;
    std::vector<double> lengths;
    size_t steps = 1;

public:
    Sequence shot;
    void Prepare();
    size_t Samples() const { return lengths.size(); }
    float3 Position(float time) const;
    template<class T>
    float ChannelTime(const Track<T>& channel, float time) const {
        const auto& keys = channel.GetKeyframes();
        if (shot.ease == Ease::Linear || keys.size() < 2 || time <= keys.front().time || time >= keys.back().time)
            return time;
        const double start = keys.front().time, span = keys.back().time - start;
        double t = (time - start) / span;
        if (shot.ease == Ease::In) t *= t;
        else if (shot.ease == Ease::Out) t *= 2 - t;
        else t = t * t * (3 - 2 * t);
        return static_cast<float>(start + span * t);
    }
};
