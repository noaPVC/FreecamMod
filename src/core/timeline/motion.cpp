#include "core/timeline/motion.h"

void SequenceMotion::Prepare() {
    lengths.clear();
    runs.clear();
    const auto& track = shot.position;
    const auto& keys = track.GetKeyframes();
    if (!shot.constantSpeed || keys.size() < 2) return;
    steps = track.GetInterpolationType() == InterpolationType::Linear ? 1 : 64;
    lengths.resize((keys.size() - 1) * steps + 1);
    // Holds divide independent motion runs. Reset the distance sum at each hold.
    for (size_t i = 0; i + 1 < keys.size();) {
        if (keys[i].data == keys[i + 1].data) { ++i; continue; }
        const size_t first = i;
        double distance = 0;
        auto prev = keys[i].data;
        while (i + 1 < keys.size() && keys[i].data != keys[i + 1].data) {
            for (size_t j = 1; j <= steps; ++j) {
                const auto p = j == steps ? keys[i + 1].data : track.Segment(i, float(j) / steps);
                const auto d = p - prev;
                distance += std::sqrt(double(d.x) * d.x + double(d.y) * d.y + double(d.z) * d.z);
                lengths[i * steps + j] = distance;
                prev = p;
            }
            ++i;
        }
        runs.push_back({first, i});
    }
}

float3 SequenceMotion::Position(float time) const {
    const auto& track = shot.position;
    const auto& keys = track.GetKeyframes();
    const float t = ChannelTime(track, time);
    auto run = std::lower_bound(runs.begin(), runs.end(), t,
        [&](const Run& r, float value) { return keys[r.last].time < value; });
    if (run == runs.end() || t <= keys[run->first].time) return track.Evaluate(t);
    if (t >= keys[run->last].time) return keys[run->last].data;
    const size_t first = run->first * steps, last = run->last * steps;
    const double start = keys[run->first].time;
    const double target = lengths[last] * ((t - start) / (keys[run->last].time - start));
    // Use the first strictly greater distance so coincident spline samples
    // cannot give us a zero-length interval when we invert the distance table.
    auto next = std::upper_bound(lengths.begin() + first, lengths.begin() + last + 1, target);
    if (next == lengths.begin() + last + 1) return keys[run->last].data;
    const size_t k = next - lengths.begin() - 1;
    const double u = (target - lengths[k]) / (lengths[k + 1] - lengths[k]);
    return track.Segment(k / steps, float((k % steps + u) / steps));
}
