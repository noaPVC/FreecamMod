#pragma once
#include "core/game_data/game_data.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace ShotMotion {
struct Shake {
    float centimetres=0, degrees=0, hz=1;
    unsigned seed=1;
};

// One noise curve per local axis. The result is a pure function of take time
// rather than frame count. Interpolation has zero slope at each join.
inline float Knot(unsigned seed, unsigned channel, uint32_t i) {
    auto h=(i*2246822519u)^(seed*3266489917u)^(channel*2654435761u);
    h^=h>>16; h*=0x7feb352du; h^=h>>15; h*=0x846ca68bu; h^=h>>16;
    return float(h>>8)*(2.f/16777215.f)-1.f;
}
inline float Noise(unsigned seed,unsigned channel,double time) {
    const auto index=static_cast<uint32_t>(time);
    const auto u=float(time-index);
    const auto t=u*u*u*(10+u*(6*u-15));
    return std::lerp(Knot(seed,channel,index),Knot(seed,channel,index+1u),t);
}
inline bool Apply(GameData::Camera& c,Shake settings,double seconds) {
    if(!(seconds>=0 && seconds<1e7 && settings.hz>0 && settings.hz<=30 &&
         settings.degrees>=0 && settings.degrees<=15 &&
         settings.centimetres>=0 && settings.centimetres<=100)) return false;
    if(!settings.degrees && !settings.centimetres) return false;
    auto noise=[&](unsigned channel){return Noise(settings.seed,channel,seconds*settings.hz);};
    const auto r=c.right(), u=c.up(), f=c.forward();
    if(!(std::abs(r.lengthSquared()-1)<0.002f && std::abs(u.lengthSquared()-1)<0.002f &&
         std::abs(f.lengthSquared()-1)<0.002f && (float3::cross(u,f)-r).lengthSquared()<.00001f)) return false;
    if(settings.centimetres)
        c.matrix.position()+=(r*noise(1)+u*noise(2)+f*noise(3))*(settings.centimetres*.01f);
    if(settings.degrees) {
        const auto scale=settings.degrees*.017453292519943295f;
        const auto m=EulerAngles(noise(4)*scale,noise(5)*scale,noise(6)*scale).toQuaternion().toRotationMatrix();
        c.matrix.c0=float4(r*m.c0.x+u*m.c1.x+f*m.c2.x,0);
        c.matrix.c1=float4(r*m.c0.y+u*m.c1.y+f*m.c2.y,0);
        c.matrix.c2=float4(r*m.c0.z+u*m.c1.z+f*m.c2.z,0);
    }
    return true;
}

enum class Follow { Started, Applied, Missing, Discontinuity };
class Translation {
    std::optional<float3> first;
    float3 last{};
public:
    void Reset(){first.reset();}
    // Apply to a newly evaluated base position only. The caller stops playback
    // on failure instead of silently adopting a different coordinate frame.
    Follow Offset(std::optional<float3> player, float3& position) {
        if(!player || !(std::abs(player->x)<=1e5f && std::abs(player->y)<=1e5f && std::abs(player->z)<=1e5f))
            return Follow::Missing;
        if(!first){first=last=*player;return Follow::Started;}
        if((*player-last).lengthSquared()>32.f*32.f) return Follow::Discontinuity;
        position+=(*player-*first);
        last=*player;
        return Follow::Applied;
    }
};
}
