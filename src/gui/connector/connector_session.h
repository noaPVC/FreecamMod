#pragma once
#include "core/game_data/game_data.h"
#include "utils/debug.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <type_traits>

// Independent implementation of the x64 IGCS Connector 2.7 camera ABI.
// Layout and units from CameraToolsData.h, CameraToolsConnector.h and ConstantsEnums.h.
namespace CameraLink {
struct Frame {
    uint8_t enabled{}, locked{}, reserved[2]{};
    float degrees{};
    float3 position{};
    float xyzw[4]{0,0,0,1};
    float3 up{},right{},forward{};
    float pitch{},yaw{},roll{};
};
static_assert(std::is_trivially_copyable_v<Frame> && sizeof(Frame)==84);
static_assert(offsetof(Frame,xyzw)==20 && offsetof(Frame,up)==36 && offsetof(Frame,pitch)==72);
using Clock = std::chrono::steady_clock;
inline bool Fill(const GameData::Camera& c, bool locked, Frame& out) {
    auto f=c.forward(), u=c.up(), r=c.right(), p=c.matrix.c3.xyz();
    if(!(c.fov>0 && c.fov<3.141593f && std::abs(p.x)<=1e6f && std::abs(p.y)<=1e6f &&
         std::abs(p.z)<=1e6f && std::abs(f.lengthSquared()-1)<0.002f &&
         std::abs(u.lengthSquared()-1)<0.002f && std::abs(r.lengthSquared()-1)<0.002f &&
         (float3::cross(u,f)-r).lengthSquared()<0.00001f)) return false;
    auto q=Quaternion::fromRotationMatrix({{r.x,u.x,f.x},{r.y,u.y,f.y},{r.z,u.z,f.z}});
    out={}; out.enabled=1; out.locked=locked;
    out.degrees=c.fov*57.29577951308232f;
    out.position=p;out.up=u;out.right=r;out.forward=f;
    out.xyzw[0]=q.x;out.xyzw[1]=q.y;out.xyzw[2]=q.z;out.xyzw[3]=q.w;
    const auto angles=c.GetEuler();
    out.pitch=angles.pitch;
    out.yaw=angles.yaw;
    out.roll=angles.roll;
    return true;
}
class Session {
    std::mutex guard;
    std::atomic<bool> connected{false};
    std::atomic<unsigned> skipped{0};
    Frame current{}, base{};
    bool playing=false;
    int mode=-1;
    unsigned moves{},invalid{},samples{};
    double pan=0;
    float shiftX=0,shiftY=0,lens=0;
    Clock::time_point last{},began{};
    void Finish(const char* reason) {
        if(mode<0) return;
        LOG_INFO("connector.end reason=%s mode=%d moves=%u rejected=%u samples=%u skipped=%u ms=%.2f",reason,
                 mode,moves,invalid,samples,skipped.exchange(0),
                 std::chrono::duration<double,std::milli>(Clock::now()-began).count());
        mode=-1;
    }
public:
    bool Enabled() const { return connected.load(); }
    void Enable(bool value) {
        std::lock_guard lock(guard);
        Finish("disconnect");
        connected=value;
        current={};playing=false;last={};
        LOG_INFO("connector.state enabled=%d skipped=%u",value,skipped.exchange(0));
    }
    // Invoked after saving the unmodified shot. Offsets never feed the next update.
    void Camera(GameData::Camera* camera, bool locked, bool busy) {
        if(!connected) return;
        std::unique_lock lock(guard,std::try_to_lock);
        if(!lock){++skipped;return;}
        if(!connected) return;
        const auto now=Clock::now();
        playing=busy;
        if(!camera || !Fill(*camera,locked,current)) {
            current={};Finish("camera_unavailable");return;
        }
        last=now;
        if(mode<0) return;
        if(!locked || busy || now-began>std::chrono::minutes(10)) {
            Finish(!locked?"unlocked":busy?"playback":"timeout");
            return;
        }
        const float s=float(std::sin(pan)),c=float(std::cos(pan));
        auto candidate=*camera;
        candidate.matrix.c0=float4(base.right*c-base.forward*s,0);
        candidate.matrix.c1=float4(base.up,0);
        candidate.matrix.c2=float4(base.forward*c+base.right*s,0);
        candidate.matrix.position()=base.position+base.right*shiftX+base.up*shiftY;
        candidate.fov=lens;
        if(!Fill(candidate,true,current)) { Finish("invalid_pose");return; }
        *camera=candidate;
        ++samples;
    }
    Frame Get() {
        std::lock_guard lock(guard);
        if(!connected || !current.enabled || Clock::now()-last>std::chrono::seconds(2)) return {};
        return current;
    }
    int Start(uint8_t kind) {
        std::lock_guard lock(guard);
        if(!connected) return 4; // Late callback after deactivation. Logger may already be stopped.
        const auto now=Clock::now();
        int result=kind>1 ? 4 : !current.enabled || now-last>std::chrono::seconds(2) ? 1 :
                   playing ? 2 : mode>=0 ? 3 : !current.locked ? 4 : 0;
        LOG_INFO("connector.start source=addon type=%u result=%d locked=%d",unsigned(kind),result,current.locked);
        if(result) return result;
        mode=kind; moves=invalid=samples=0; base=current; began=now;
        shiftX=shiftY=0;pan=0;lens=base.degrees/57.29577951308232f;
        return 0;
    }
    void Panorama(float angle) {
        std::lock_guard lock(guard);
        if(mode!=0 || !(std::abs(angle)<=6.283186f)){++invalid;return;}
        pan=std::remainder(pan+angle,6.283185307179586); ++moves;
    }
    void Multi(float x,float y,float deg,bool fromStart) {
        std::lock_guard lock(guard);
        const float nx=(fromStart?0:shiftX)+x, ny=(fromStart?0:shiftY)+y;
        if(mode!=1 || !(std::abs(nx)<=1000 && std::abs(ny)<=1000 && std::isfinite(deg) && deg<179.4f)) {
            ++invalid;return;
        }
        shiftX=nx;shiftY=ny;
        if(deg>0) lens=deg/57.29577951308232f;
        ++moves;
    }
    void End() {
        std::lock_guard lock(guard);
        if(mode>=0) {current=base;Finish("addon");}
    }
};
}
