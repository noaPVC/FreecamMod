#pragma once
#include "core/features/flight_observation.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <locale>
#include <sstream>

namespace Flight {
// Read-only demand. Each bit indexes a catalogue entry, never a game address or mask.
class Scenery {
    struct Box { float3 lo, hi; uint32_t bit; };
    static constexpr unsigned MaxBoxes = 128;
    std::array<Box, MaxBoxes> boxes{};
    std::array<double, 32> until{};
    Block block{};
    std::array<std::string, 32> names;
    unsigned count{}, pieces{}, group{}, segment{};

    bool Parse(std::istream& in) {
        std::string magic;
        int a, x, z, v;
        if (!(in >> magic >> a >> x >> z >> v >> group >> pieces) || magic != "FCVIS1" ||
            a < 10 || a > 61 || x < 0 || x > 99 || z < 0 || z > 99 || v < 0 || v > 99 ||
            group >= 256 || pieces == 0 || pieces > until.size()) return false;
        block = {uint8_t(a), uint8_t(x), uint8_t(z), uint8_t(v)};
        for (unsigned i = 0; i < pieces; ++i) {
            unsigned n{};
            auto& name = names[i];
            if (!(in >> name >> n) || name.size() > 32 || name[0] != 'm' ||
                name.find_first_not_of("0123456789_", 1) != std::string::npos ||
                !n || n > MaxBoxes - count) return false;
            for (unsigned j = 0; j < i; ++j) if (name == names[j]) return false;
            auto axis = [](float l, float h) { return l >= -10000 && h <= 10000 && l <= h; };
            for (unsigned j = 0; j < n; ++j) {
                auto& b = boxes[count++];
                auto& l = b.lo;
                auto& h = b.hi;
                if (!(in >> l.x >> l.y >> l.z >> h.x >> h.y >> h.z) ||
                    !axis(l.x, h.x) || !axis(l.y, h.y) || !axis(l.z, h.z)) return false;
                b.bit = uint32_t{1} << i;
            }
        }
        in >> std::ws;
        return in.eof();
    }

public:
    // Called before capture begins. No catalogue or an invalid one leaves selection disabled.
    bool Load(const std::filesystem::path& path) {
        *this = {};
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) return false;
        const auto size = file.tellg();
        if (size <= 0 || size > 32768) return false;
        std::string bytes(size_t(size), '\0');
        if (!file.seekg(0).read(bytes.data(), size)) return false;
        std::istringstream input(bytes);
        input.imbue(std::locale::classic());
        if (Parse(input)) return true;
        *this = {};
        return false;
    }
    Block Map() const { return block; }
    const std::string& Name(unsigned i) const { return names.at(i); }
    unsigned Size() const { return pieces; }
    unsigned Boxes() const { return count; }
    unsigned Group() const { return group; }
    void Reset() { until.fill(-1.); segment = 0; }

    std::optional<uint32_t> Update(const Observation& s, unsigned currentSegment, double seconds, float range = 0) {
        const auto eye = s.CameraInPlayerBlock();
        if (!pieces || !currentSegment || s.readFailed || s.playerBlock != block || !eye ||
            !s.forward || !s.up || !s.aspect || !s.nearPlane || !s.farPlane ||
            *s.nearPlane >= *s.farPlane || !s.fovRadians || !(*s.fovRadians < 3.1415926f)) {
            Reset();
            return {};
        }
        if (currentSegment != segment) { Reset(); segment = currentSegment; }
        const float3 f = *s.forward, u = *s.up, r = float3::cross(u, f);
        const float y = std::tan(*s.fovRadians * .5f), x = y * *s.aspect;
        const float3 normals[]{ f*x + r, f*x - r, f*y + u, f*y - u };
        uint32_t mask = 0;
        for (unsigned i = 0; i < count; ++i) {
            const auto& b = boxes[i];
            if (mask & b.bit) continue;
            const auto lo = b.lo - *eye, hi = b.hi - *eye;
            if (range > 0) {
                auto closest = [](float a, float b) { return a > 0 ? a : b < 0 ? b : 0.f; };
                const float3 nearest{closest(lo.x, hi.x), closest(lo.y, hi.y), closest(lo.z, hi.z)};
                if (nearest.lengthSquared() > range * range) continue;
            }
            // Farthest corner along each inward plane normal. Conservative for large boxes.
            auto support = [&](float3 n) {
                return n.x * (n.x > 0 ? hi.x : lo.x) + n.y * (n.y > 0 ? hi.y : lo.y)
                    + n.z * (n.z > 0 ? hi.z : lo.z);
            };
            if (support(f) < *s.nearPlane || support(f * -1.f) < -*s.farPlane) continue;
            bool inside = true;
            for (auto n : normals) if (support(n) < 0) { inside = false; break; }
            if (inside) mask |= b.bit;
        }
        for (unsigned i = 0; i < pieces; ++i) {
            const auto bit = uint32_t{1} << i;
            if (mask & bit) until[i] = seconds + .3;
            else if (seconds < until[i]) mask |= bit;
        }
        return mask;
    }
};
}
