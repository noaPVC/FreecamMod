#include "core/features/grid_policy.h"
#include <cstdio>
#include <initializer_list>
#include <limits>
using namespace Grid;
#define CHECK(q) do { if (!(q)) { std::printf("grid failed line %d\n",__LINE__);return 1; } } while(0)
int main() {
    constexpr Id p=0x3c303000, next=p+0x100, target=p+0x30000;
    Frame f{1000,p,target,{710,0},{0,0}};
    CHECK(Eligible(f,1200) && !Eligible(f,999) && !Eligible(f,1201));
    for (auto bad:{0u,0x0f000000u,0x3d303000u,p+1,0x3c404000u}) {
        auto other=f; other.camera=bad;
        CHECK(!Eligible(other,1000));
    }
    CHECK(Small(0x3d303000) && !Small(0x3d303800));
    for(float x:{769.f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
        auto other=f; other.delta.x=x; CHECK(!Eligible(other,1000));
    }
    Requests native{},out{},pins{};
    Id tracked[]{p,next,p+1,target,p};
    CHECK(native.Pin(next) && Plan(native,tracked,5,p,out,pins));
    CHECK(native.count==1 && out.count==2 && out.Has(p) && out.Has(next) && !out.Has(target));
    CHECK(pins.count==2 && out.Covers(pins) && !native.Covers(pins));
    CHECK(!Plan(native,tracked+1,3,p,out,pins));
    CHECK(!Plan(native,tracked,129,p,out,pins));
    native.count=28;
    CHECK(!Plan(native,tracked,5,p,out,pins) && native.count==28 && out.count==2);
    native.count=33;
    CHECK(!Plan(native,tracked,5,p,out,pins) && !native.Has(next));
    Guard g{};
    for(int i=1;i<=30;++i)
        CHECK(g.Observe(f,1000+i,{0,0},{48.5f,48.5f},{51.2f,48.5f})==(i==30));
    CHECK(g.Stable(f,1100) && !g.Stable(f,1250));
    auto moved=f; moved.feet={.51f,0};
    CHECK(!g.Stable(moved,1100));
    CHECK(!g.Observe(f,1101,{0,0},{48.5f,48.5f},{50.9f,48.5f}));
    CHECK(!g.Stable(f,1101));
    std::puts("grid OK interior=blocked drift=blocked ttl_ms=200 capacity=28 pins=2 stable=30");
}
