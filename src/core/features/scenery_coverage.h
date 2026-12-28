#pragma once
#include "core/features/scenery.h"
#include <algorithm>
#include <atomic>
#include <compare>
#include <memory>
#include <vector>

// Immutable catalog after startup. Only the camera producer touches hold times.
// The render thread takes a bounded snapshot and always passes uncertain draws.
namespace SceneryGate {
struct Coverage {
    struct Box { float3 lo, hi; };
    struct Part {
        unsigned first{}, end{};
        uint64_t hold{};
    };
    struct Key {
        unsigned indices, ib, vb, stride;
        auto operator<=>(const Key&) const = default;
    };
    struct Draw { Key key; unsigned part; };
    struct Stats { std::atomic<uint64_t> denied{}, submitted{}, filtered{}; };
    struct Area {
        Flight::Block block{};
        unsigned expanded{}, assets{};
        std::vector<Part> parts;
        std::vector<Box> boxes;
        std::vector<Draw> draws;
        // Fixed storage, allocated on profile load, never resized while attached.
        std::unique_ptr<Stats[]> counters;
    };
    std::vector<Area> areas;
    unsigned pieces{}, bounds{}, layouts{}, expanded{}, assets{};
    std::atomic<uint64_t> token{};
    std::atomic<unsigned> wanted{};
    unsigned previousSlot{};
    struct View {
        float3 eye,player,forward,up;
        float nearClip,farClip,aspect,fov;
        unsigned distance;
        bool close;
        bool operator==(const View&) const = default;
    } lastView{};
    std::atomic<uint64_t> scans{},reused{};
    uint64_t refresh{},lastReused{};
    static constexpr unsigned MinIndices=9000;
    bool Enabled() const { return !areas.empty(); }
    bool Parse(std::istream& in) {
        std::string magic;
        unsigned n;
        if (!(in>>magic>>n) || magic!="FCCOVER1" || !n || n>256) return false;
        areas.reserve(n);
        for(unsigned j=0;j<n;++j) {
            unsigned a,x,z,v,models,shapes;
            auto& m=areas.emplace_back();
            if (!(in>>a>>x>>z>>v>>m.expanded>>m.assets>>models>>shapes) ||
                a<10 || a>61 || x>99 || z>99 || v>99 || m.expanded>10000 || m.assets>50000 ||
                !(m.expanded+m.assets) || models>m.expanded || models>512 || shapes>16384 ||
                layouts+shapes>65536 || bool(models)!=bool(shapes)) return false;
            m.block={uint8_t(a),uint8_t(x),uint8_t(z),uint8_t(v)};
            for(unsigned k=0;k<j;k++) if(areas[k].block==m.block) return false;
            m.parts.reserve(models);
            m.draws.reserve(shapes);
            m.counters=std::make_unique<Stats[]>(models);
            for(unsigned k=0;k<models;k++) {
                unsigned size;
                if (!(in>>size) || !size || size>512 || bounds+size>131072 ||
                    m.boxes.size()+size>32768) return false;
                unsigned start=unsigned(m.boxes.size());
                m.parts.push_back({start,start+size});
                for(unsigned i=0;i<size;i++) {
                    auto& b=m.boxes.emplace_back();
                    auto valid=[](float l,float h){return l>=-10000 && h<=10000 && l<=h;};
                    auto &l=b.lo,&h=b.hi;
                    if (!(in>>l.x>>l.y>>l.z>>h.x>>h.y>>h.z) ||
                        !valid(l.x,h.x)||!valid(l.y,h.y)||!valid(l.z,h.z)) return false;
                }
                bounds+=size;
            }
            std::vector<bool> used(models);
            for(unsigned i=0;i<shapes;i++) {
                auto& d=m.draws.emplace_back();
                auto& k=d.key;
                if(!(in>>k.indices>>k.ib>>k.vb>>k.stride>>d.part) || d.part>=models ||
                    k.indices<MinIndices || k.indices>3000000 || k.indices%3 || k.stride<12 ||
                    k.stride>128 || k.stride%4 || k.ib>268435456 || k.vb>=k.ib ||
                    k.vb<3*k.stride || k.ib-k.vb<2*k.indices || k.ib%16 || k.vb%16 ||
                    (i && !(m.draws[i-1].key<k))) return false;
                used[d.part]=true;
            }
            if(std::find(used.begin(),used.end(),false)!=used.end()) return false;
            pieces+=models; layouts+=shapes; expanded+=m.expanded; assets+=m.assets;
        }
        in>>std::ws;
        return in.eof();
    }
    bool Load(const std::filesystem::path& file) {
        Stop(); previousSlot=0; areas.clear(); pieces=bounds=layouts=expanded=assets=0;
        std::ifstream in(file,std::ios::binary|std::ios::ate);
        if(!in || in.tellg()<=0 || in.tellg()>16*1024*1024) return false;
        in.seekg(0);
        in.imbue(std::locale::classic());
        if(Parse(in)) return true;
        areas.clear(); pieces=bounds=layouts=expanded=assets=0;
        return false;
    }
    void Stop() { token=0; wanted=0; }
    const Area* Active(uint64_t t) const {
        const auto slot=unsigned(t&65535);
        return (slot && slot<=areas.size()) ? &areas[slot-1] : nullptr;
    }
    // Returns 0 for missing inputs, 1 for an exact map, 2 for another area.
    unsigned Sample(const Flight::Observation& s, uint64_t ms, unsigned range, bool reset) {
        if(!s.playerBlock || s.readFailed) { Stop(); return 0; }
        unsigned slot=0;
        while(slot<areas.size() && areas[slot].block!=*s.playerBlock) ++slot;
        if(slot==areas.size()) { Stop(); return 2; }
        const auto eye=s.CameraInPlayerBlock();
        if(!eye || !s.player || !s.forward || !s.up || !s.nearPlane || !s.farPlane ||
            !s.aspect || !s.fovRadians || !(*s.aspect>=.1f && *s.aspect<=16 && *s.fovRadians>0 &&
            *s.fovRadians<3.1415926f && *s.nearPlane>0 && *s.nearPlane<*s.farPlane) ||
            !(eye->lengthSquared()<1.e11f) || !((*s.player+*s.origin).lengthSquared()<1.e10f) ||
            !(std::abs(s.forward->lengthSquared()-1)<.01f && std::abs(s.up->lengthSquared()-1)<.01f &&
            std::abs(float3::dot(*s.up,*s.forward))<.01f)) { Stop(); return 0; }
        auto& m=areas[slot];
        reset=reset || !token.load() || previousSlot!=slot;
        previousSlot=slot;
        const auto f=*s.forward,u=*s.up,r=float3::cross(u,f);
        const View view{*eye,*s.player+*s.origin,f,u,*s.nearPlane,*s.farPlane,*s.aspect,
            *s.fovRadians,range,(*s.camera-*s.player).lengthSquared()<=625.f};
        // Reuse the published stamp as-is. Re-stamping without publishing all
        // the corresponding denied bits would make every draw fail open.
        if (!reset && view==lastView && ms>=(token.load()>>16) && ms<refresh) {
            lastReused=ms;
            ++reused;
            return 1;
        }
        const auto previousStamp=token.load()>>16;
        lastView=view;
        refresh=ms+100;
        ++scans;
        const float y=std::tan(*s.fovRadians*.5f),x=y * *s.aspect;
        const float3 normals[]={f*x+r,f*x-r,f*y+u,f*y-u};
        const auto player=*s.player+*s.origin;
        const uint64_t stamp=(ms<<16)|(slot+1);
        unsigned count=0;
        for(unsigned i=0;i<m.parts.size();i++) {
            auto& p=m.parts[i];
            if(reset) p.hold=0;
            else if(lastReused>previousStamp && p.hold==previousStamp+300) p.hold=lastReused+300;
            // Keep the player's immediate surroundings intact even at short ranges.
            bool show=view.close;
            for(unsigned k=p.first;k<p.end && !show;k++) {
                const auto& b=m.boxes[k];
                auto distance=[&](float3 pos){
                    auto axis=[](float a,float b){return a>0?a:b<0?b:0.f;};
                    const auto l=b.lo-pos,h=b.hi-pos;
                    return float3{axis(l.x,h.x),axis(l.y,h.y),axis(l.z,h.z)}.lengthSquared();
                };
                if(distance(player)<=400.f) {show=true;break;}
                if(distance(*eye)>float(range*range)) continue;
                auto lo=b.lo-*eye,hi=b.hi-*eye;
                // Pick the corner furthest along each inward plane normal. Only
                // reject the box if even that corner is outside the plane.
                auto support=[&](float3 n){
                    return n.x*(n.x>0?hi.x:lo.x)+n.y*(n.y>0?hi.y:lo.y)+n.z*(n.z>0?hi.z:lo.z);
                };
                if(support(f)<*s.nearPlane || support(f*-1.f)<-*s.farPlane) continue;
                show=true;
                for(auto n:normals) if(support(n)<0) { show=false;break; }
            }
            if(show) p.hold=ms+300;
            else if(ms<p.hold) refresh=(std::min)(refresh,p.hold);
            show=show || ms<p.hold;
            count+=show;
            m.counters[i].denied.store(show?0:stamp,std::memory_order_relaxed);
        }
        lastReused=0;
        wanted=count;
        token.store(stamp,std::memory_order_release);
        return 1;
    }
    static const Draw* Find(const Area& a, Key key) {
        auto it=std::lower_bound(a.draws.begin(),a.draws.end(),key,[](const Draw& d,Key k){return d.key<k;});
        return it!=a.draws.end() && it->key==key ? &*it : nullptr;
    }
    bool Denied(const Area& a, unsigned part, uint64_t stamp) const {
        return stamp && a.counters[part].denied.load(std::memory_order_relaxed)==stamp && token.load()==stamp;
    }
};
}
