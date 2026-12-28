#include "core/timeline/sequence.h"
#include <array>
#include <charconv>
#include <utility>

namespace {
constexpr std::string_view modes[]{"linear", "catmull"};
constexpr std::string_view easing[]{"linear", "in", "out", "smooth"};

template<class Enum, size_t N>
bool Token(std::string_view value, const std::string_view (&names)[N], Enum& result) {
    for (size_t i = 0; i < N; ++i) if (value == names[i]) {
        result = static_cast<Enum>(i);
        return true;
    }
    return false;
}

bool Number(std::string_view token, float& value) {
    auto end = token.data() + token.size();
    auto result = std::from_chars(token.data(), end, value, std::chars_format::general);
    return result.ec == std::errc{} && result.ptr == end && std::isfinite(value);
}

template<class T>
bool Append(Track<T>& track, float time, T data) {
    if (!track.GetKeyframes().empty() && time <= track.GetLastKeyframeTime()) return false;
    return track.AddKeyframe({data, time});
}
}

bool Sequence::Valid() const {
    // Track mutators enforce finite, strictly ordered keys and the per-track limit.
    const auto validMode = [](const auto& track) {
        return static_cast<unsigned>(track.GetInterpolationType()) < std::size(modes);
    };
    return duration > 0 && duration <= SequenceLimits::Duration && LastTime() <= duration &&
        static_cast<unsigned>(ease) < std::size(easing) && validMode(position) && validMode(rotation) && validMode(fov);
}

bool Fcseq::SafeName(std::string_view name) {
    if (name.empty() || name.size() > MaxName) return false;
    std::string upper;
    for (char c : name) {
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
        upper += c;
    }
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL") return false;
    return !(upper.size() == 4 && (upper.starts_with("COM") || upper.starts_with("LPT")) &&
        upper[3] >= '0' && upper[3] <= '9');
}

bool Fcseq::Parse(std::string_view bytes, Sequence& output, std::string& error) {
    Sequence s;
    size_t line = 0;
    int group = 0;
    auto fail = [&](const char* reason) {
        error = "Line " + std::to_string(line) + " - " + reason;
        return false;
    };
    if (bytes.size() > MaxBytes) return fail("File exceeds 8 MiB");
    while (!bytes.empty()) {
        ++line;
        const auto newline = bytes.find('\n');
        auto row = bytes.substr(0, newline);
        if (newline != bytes.npos && row.ends_with('\r')) row.remove_suffix(1);
        bytes.remove_prefix(newline == bytes.npos ? bytes.size() : newline + 1);
        std::array<std::string_view, 6> w{};
        size_t n = 0;
        for (;;) {
            auto space = row.find(' ');
            if (n == w.size() || row.empty() || !space) return fail("Expected single spaces and no empty fields");
            w[n++] = row.substr(0, space);
            if (space == row.npos) break;
            row.remove_prefix(space + 1);
        }
        if (line == 1) {
            if (n != 2 || w[0] != "FCSEQ" || w[1] != "1") return fail("Expected FCSEQ 1");
        } else if (line == 2) {
            if (n != 2 || w[0] != "duration" || !Number(w[1], s.duration) || !s.Valid())
                return fail("Duration must be positive and at most 3600 seconds");
        } else if (line == 3) {
            InterpolationType p, r, f;
            if (n != 4 || w[0] != "modes" || !Token(w[1], modes, p) || !Token(w[2], modes, r) ||
                !Token(w[3], modes, f)) return fail("Expected three linear or catmull modes");
            s.position.SetInterpolationType(p);
            s.rotation.SetInterpolationType(r);
            s.fov.SetInterpolationType(f);
        } else if (line == 4) {
            if (n != 3 || w[0] != "motion" || (w[1] != "0" && w[1] != "1") || !Token(w[2], easing, s.ease))
                return fail("Invalid speed flag or easing");
            s.constantSpeed = w[1] == "1";
        } else if (w[0] == "end") {
            if (n != 1 || !bytes.empty()) return fail("Unexpected trailing data");
            output = std::move(s);
            error.clear();
            return true;
        } else {
            const int kind = w[0] == "p" ? 1 : w[0] == "r" ? 2 : w[0] == "f" ? 3 : 0;
            if (!kind || kind < group || n != (kind == 1 ? 5 : kind == 2 ? 6 : 3))
                return fail("Expected ordered p, r, f rows or end");
            group = kind;
            float v[6]{};
            for (size_t i = 1; i < n; ++i) if (!Number(w[i], v[i])) return fail("Invalid finite decimal");
            if (v[1] < 0 || v[1] > s.duration) return fail("Time outside duration");
            if (kind == 1 && !SequenceLimits::Valid(float3(v[2],v[3],v[4]))) return fail("Position outside range");
            if (kind == 2 && !SequenceLimits::Valid(Quaternion(v[2],v[3],v[4],v[5]))) return fail("Expected unit XYZW");
            if (kind == 3 && !SequenceLimits::Valid(v[2])) return fail("FOV outside range in radians");
            if (!(kind == 1 ? Append(s.position, v[1], float3(v[2],v[3],v[4])) :
                  kind == 2 ? Append(s.rotation, v[1], Quaternion(v[2],v[3],v[4],v[5])) :
                              Append(s.fov, v[1], v[2])))
                return fail("Times must increase, up to 18000 keys per track");
        }
    }
    return fail("Missing end");
}

bool Fcseq::Encode(const Sequence& s, std::string& bytes) {
    if (!s.Valid()) return false;
    std::string out = "FCSEQ 1\nduration";
    auto number = [&](float value) {
        char buf[64];
        auto result = std::to_chars(buf, buf + sizeof(buf), value, std::chars_format::general);
        out += ' ';
        out.append(buf, result.ptr);
    };
    number(s.duration);
    out += "\nmodes ";
    for (auto mode : {s.position.GetInterpolationType(), s.rotation.GetInterpolationType(), s.fov.GetInterpolationType()}) {
        out += modes[static_cast<unsigned>(mode)];
        out += ' ';
    }
    out.back() = '\n';
    out += s.constantSpeed ? "motion 1 " : "motion 0 ";
    out += easing[static_cast<unsigned>(s.ease)];
    for (auto& k : s.position.GetKeyframes()) {
        out += "\np"; number(k.time); number(k.data.x); number(k.data.y); number(k.data.z);
    }
    for (auto& k : s.rotation.GetKeyframes()) {
        out += "\nr"; number(k.time); number(k.data.x); number(k.data.y); number(k.data.z); number(k.data.w);
    }
    for (auto& k : s.fov.GetKeyframes()) { out += "\nf"; number(k.time); number(k.data); }
    out += "\nend\n";
    if (out.size() > MaxBytes) return false;
    bytes.swap(out);
    return true;
}
