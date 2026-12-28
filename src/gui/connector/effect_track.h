#pragma once
#include "utils/debug.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <windows.h>

namespace CameraLink {
// Render thread only. Connector 2.7 queues work at ReShade Present and has
// no path-count, ownership or acknowledgement API. Use a single opt-in
// path in a fresh session. Never clear/remove a path or load an add-on here.
class EffectTrack {
    using Add=void(*)();
    using Append=void(*)(int);
    using Set=void(*)(int,int);
    using Blend=void(*)(int,int,int,float);
    Add add{};
    Append append{};
    Set set{};
    Blend blend{};
    struct Cue { float time; int slot; };
    static constexpr int limit=64;
    std::array<Cue,limit> cues{};
    int count{},submitted{};
    uint64_t generation{},sends{},duplicates{},declined{};
    bool following{},wasPlaying{};
    float last=-1;
    bool Reject(const char* reason) {
        ++declined;
        LOG_WARN("connector.cue source=menu outcome=rejected reason=%s active=%d sent=%d",reason,count,submitted);
        return false;
    }
public:
    void Bind(HMODULE module) {
        if (!module) return;
        add=reinterpret_cast<Add>(GetProcAddress(module,"addCameraPath"));
        append=reinterpret_cast<Append>(GetProcAddress(module,"appendStateSnapshotToPath"));
        set=reinterpret_cast<Set>(GetProcAddress(module,"setReshadeState"));
        blend=reinterpret_cast<Blend>(GetProcAddress(module,"setReshadeStateInterpolated"));
    }
    bool Available() const { return add && append && set && blend; }
    bool Full() const { return submitted==limit; }
    bool Following() const { return following; }
    int Count() const { return count; }
    int Total() const { return submitted; }
    float Time(int i) const { return i>=0 && i<count ? cues[i].time : -1; }
    void Forget(const char* reason) {
        if(count) LOG_INFO("connector.cue source=%s outcome=unlinked count=%d total=%d sends=%llu duplicates=%llu rejected=%llu",
            reason,count,submitted,sends,duplicates,declined);
        count=0; following=wasPlaying=false; last=-1;
    }
    void Close() {
        Forget("unload");
        *this={};
    }
    bool Capture(uint64_t doc,float t,bool authorized) {
        if (!authorized || !Available()) return Reject("inactive_or_partial_api");
        if (!(t>=0 && t<=3600) || Full()) return Reject("limit");
        if (count && generation!=doc) return Reject("document_changed");
        int at=0;
        while (at<count && cues[at].time<t) ++at;
        if ((at<count && cues[at].time-t<.001f) || (at && t-cues[at-1].time<.001f))
            return Reject("duplicate_time");
        if (!submitted) add();
        append(0);
        // Keep connector slot numbers stable when keys are captured out of
        // chronological order. Deferred appends must never race a removal.
        std::move_backward(cues.begin()+at,cues.begin()+count,cues.begin()+count+1);
        cues[at]={t,submitted++};
        ++count; generation=doc; last=-1;
        LOG_INFO("connector.cue source=menu outcome=requested slot=%d time_s=%.4f count=%d limit=%d",submitted-1,t,count,limit);
        return true;
    }
    void Follow(bool on) {
        following=on && count && Available();
        wasPlaying=false;
        last=-1;
        LOG_INFO("connector.cue source=menu follow=%d count=%d sends=%llu",int(following),count,sends);
    }
    bool Preview(int index) {
        if (index<0 || index>=count || !Available()) return Reject("bad_index");
        set(0,cues[index].slot);
        ++sends;
        last=-1;
        LOG_INFO("connector.cue source=preview outcome=requested slot=%d",cues[index].slot);
        return true;
    }
    void Tick(uint64_t doc,float t,bool playing,bool available) {
        if (!count) return;
        if (doc!=generation) { Forget("switch"); return; }
        if (!available || !following || !(t>=0 && t<=3600)) {
            wasPlaying=false; last=-1;
            return;
        }
        // Include the final displayed pose when playback reaches its end.
        if (!playing && !wasPlaying) return;
        wasPlaying=playing;
        const float sample=std::clamp(t,cues[0].time,cues[count-1].time);
        if (sample==last) { ++duplicates; return; }
        last=sample;
        int i=0;
        while(i+1<count && sample>=cues[i+1].time) ++i;
        const auto& a=cues[i];
        if (sample==a.time || i+1==count) set(0,a.slot);
        else {
            const auto& b=cues[i+1];
            blend(0,a.slot,b.slot,(sample-a.time)/(b.time-a.time));
        }
        ++sends;
    }
};
}
