// Owned memory only, no game or runtime hooks.
#include "hook/fog_control.cpp"
#include <cstdio>
namespace Fog {
namespace {
Input captured;
bool passed;
unsigned calls;
void Sink(void* p,const Input* input) {
    ++calls;
    passed=p==input;
    if(input) std::memcpy(&captured,input,sizeof captured);
}
}
#define CHECK(q) do { if(!(q)) { std::printf("fog fixture failed line %d\n",__LINE__);return 1; } } while(0)
int Test() {
    Input src{};
    src.enabled=1;
    src.fixed=.25f;
    src.height=.0625f;
    src.tail[0xc3]=35;
    attached=true;
    expected=42;
    original=Sink;
    Camera(true);
    for(int i=0;i<=100;++i) {
        level=i;
        Forward(&src,&src,42);
        CHECK(passed==(i==50));
        auto target=src;
        target.fixed*=i/50.f;
        target.height*=i/50.f;
        // At zero preserve the native pass and clear only the densities.
        CHECK(captured.enabled==src.enabled);
        CHECK(std::memcmp(&captured,&target,sizeof target)==0);
        CHECK(src.enabled && src.fixed==.25f && src.height==.0625f);
    }
    CHECK(changed==100 && calls==101);
    src.height=.125f;
    Forward(&src,&src,42);
    CHECK(captured.height==.25f);
    Forward(&src,&src,43);
    CHECK(passed && unexpected==1);
    cameraMs=GetTickCount64()-501;
    Forward(&src,&src,42);
    CHECK(passed && expired==1);
    Camera(true);
    src.enabled=0;
    Forward(&src,&src,42);
    CHECK(passed && !captured.enabled);
    src.enabled=1;
    src.height=NAN;
    Forward(&src,&src,42);
    CHECK(passed && invalid==1);
    src.height=.0625f;
    level=-1;
    Forward(&src,&src,42);
    CHECK(passed && invalid==2);
    level=0;
    Pump();
    Camera(false);
    Pump();
    Forward(&src,&src,42);
    CHECK(passed && level==50 && captured.enabled && changed==101);
    Logger::Drain();
    bool menu=false,stop=false;
    for (auto& s:Logger::GetLogLines()) {
        menu|=s.find("fog.stats source=menu level=0")!=std::string::npos;
        stop|=s.find("fog.stats source=camera_stop level=50")!=std::string::npos &&
              s.find("changed=101 invalid=2 expired=1 unexpected=1")!=std::string::npos;
    }
    CHECK(menu && stop);
    return 0;
}
}
int main() { return Fog::Test(); }
