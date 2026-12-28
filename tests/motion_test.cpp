#include <iostream>
#include <stdexcept>
#include <limits>
#include "core/features/shot_motion.h"
#define CHECK(c) do { if(!(c)) throw std::runtime_error(#c); } while(0)
int main() try {
    using namespace ShotMotion;
    GameData::Camera base{};
    base.matrix.position()={4,-9,12};
    base.fov=.94f;
    const auto p=base.matrix.c3.xyz();
    Shake settings{8,2,3.2f,923};
    for(int i=0;i<3601;i++) {
        const double seconds=i/30.;
        auto c=base;
        CHECK(Apply(c,settings,seconds));
        CHECK(c.fov==base.fov && (c.matrix.c3.xyz()-p).length()<=.139f);
        CHECK((float3::cross(c.up(),c.forward())-c.right()).length()<.00001f);
        for(int hz:{60,120}) {
            auto repeat=base;
            CHECK(Apply(repeat,settings,(i*(hz/30))/double(hz)));
            CHECK(repeat.matrix.c3==c.matrix.c3 && repeat.matrix.c0==c.matrix.c0 && repeat.matrix.c2==c.matrix.c2);
        }
    }
    auto c=base;
    CHECK(!Apply(c,{},1) && c.matrix.c3==base.matrix.c3);
    CHECK(!Apply(c,settings,std::numeric_limits<float>::quiet_NaN()));
    CHECK(Apply(c,{0,1,1,1},2) && c.matrix.c3==base.matrix.c3 && c.matrix.c0!=base.matrix.c0);
    c=base;
    CHECK(Apply(c,{8,0,1,1},2) && c.matrix.c3!=base.matrix.c3 && c.matrix.c0==base.matrix.c0);
    auto d=base;
    CHECK(Apply(d,{8,0,1,2},2) && c.matrix.c3!=d.matrix.c3);
    Translation translation;
    auto value=p;
    CHECK(translation.Offset(float3(50,2,-4),value)==Follow::Started && value==p);
    for(int i=0;i<1000;++i){
        value=p;
        CHECK(translation.Offset(float3(51,5,0),value)==Follow::Applied && value==p+float3(1,3,4));
    }
    CHECK(translation.Offset(std::nullopt,value)==Follow::Missing);
    CHECK(translation.Offset(float3(500,2,3),value)==Follow::Discontinuity);
    translation.Reset();
    CHECK(translation.Offset(float3(500,2,3),value)==Follow::Started);
    std::cout<<"Shake identical at 3601 common times at 30/60/120 fps. Follow offset, missing player, discontinuity, restart passed\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what();return 1;}
