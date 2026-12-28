#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace Grid {
using Id = uint32_t;
struct Requests {
    Id ids[32]{};
    uint64_t padding{}, count{};
    bool Has(Id id) const {
        if (count > 32) return false;
        for (size_t i = 0; i < count; ++i) if (ids[i] == id) return true;
        return false;
    }
    bool Pin(Id id) {
        if (Has(id)) return true;
        if (count >= 28) return false; // reserve four native additions
        ids[count++] = id;
        return true;
    }
    bool Covers(const Requests& pins) const {
        if (pins.count > 28 || count > 32) return false;
        for (size_t i = 0; i < pins.count; ++i) if (!Has(pins.ids[i])) return false;
        return true;
    }
};
static_assert(offsetof(Requests, count) == 0x88 && sizeof(Requests) == 0x90);
struct XZ { float x{}, z{}; };
struct Frame {
    uint64_t ms{};
    Id player{}, camera{};
    XZ delta{}, feet{};
};
inline int X(Id v) { return (v >> 16) & 255; }
inline int Z(Id v) { return (v >> 8) & 255; }
inline bool Small(Id v) {
    if (v & 255) return false;
    if (v >> 24 == 60) return X(v)>=32 && X(v)<64 && Z(v)>=28 && Z(v)<64;
    return v >> 24 == 61 && X(v)>=40 && X(v)<60 && Z(v)>=32 && Z(v)<56;
}
inline bool Fresh(uint64_t ms, uint64_t now) { return ms && now >= ms && now-ms <= 200; }
inline bool Near(XZ a, XZ b, float eps) {
    return std::abs(a.x-b.x)<=eps && std::abs(a.z-b.z)<=eps;
}
inline bool At(XZ v, Id id) {
    return std::floor(v.x)==X(id) && std::floor(v.z)==Z(id);
}
inline bool Eligible(const Frame& f, uint64_t now) {
    return Fresh(f.ms,now) && Small(f.player) && Small(f.camera) &&
        (f.player>>24)==(f.camera>>24) && Near(f.delta,{},768.f) &&
        f.delta.x*f.delta.x+f.delta.z*f.delta.z<=768.f*768.f && Near(f.feet,{},100000.f);
}
// Keep the existing small blocks around the stationary player. Never mutate
// the game's input list, invent a variant or force a speculative camera ID.
inline bool Plan(const Requests& native, const Id* tracked, size_t count,
                 Id player, Requests& out, Requests& pins) {
    if (!Small(player) || native.count>28 || !count || count>128) return false;
    Requests next=native, protect{};
    for (size_t i=0;i<count;++i) {
        const auto id=tracked[i];
        if ((id>>24)!=(player>>24)) return false;
        if (std::abs(X(id)-X(player))>1 || std::abs(Z(id)-Z(player))>1) continue;
        if ((id & 15)!=0) continue;
        if (!Small(id) || !protect.Pin(id) || !next.Pin(id)) return false;
    }
    if (!protect.Has(player)) return false;
    out=next;
    pins=protect;
    return true;
}
struct Guard {
    Id home{};
    XZ feet{};
    uint64_t last{};
    unsigned observations{};
    Requests pins{};
    bool Observe(const Frame& f, uint64_t now, XZ native, XZ projected, XZ target) {
        if (!Eligible(f,now) || !Near(native,f.feet,2.f) || !At(projected,f.player) ||
            !At(target,f.camera)) {
            *this={};
            return false;
        }
        if (home!=f.player || !Fresh(last,now) || !Near(feet,f.feet,.5f)) {
            *this={};
            home=f.player;
            feet=f.feet;
        }
        last=now;
        if (observations<30) ++observations;
        return observations>=30;
    }
    bool Stable(const Frame& f, uint64_t now) const {
        return observations>=30 && home==f.player && Fresh(last,now) &&
               Eligible(f,now) && Near(feet,f.feet,.5f);
    }
};
}
