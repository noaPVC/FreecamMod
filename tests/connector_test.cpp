#include <iostream>
#include <stdexcept>
#include <limits>
#include "gui/connector/connector_link.h"
extern "C" int IGCS_StartScreenshotSession(uint8_t kind);
extern "C" void IGCS_EndScreenshotSession();
extern "C" void IGCS_MoveCameraPanorama(float angle);
extern "C" void IGCS_MoveCameraMultishot(float x,float y,float deg,bool fromStart);
#define CHECK(c) do { if(!(c)) throw std::runtime_error(#c); } while(0)
int main(int argc,char** argv) try {
    using namespace CameraLink;
    const auto dir = std::filesystem::current_path() / "evidence" / ("connector-" + std::to_string(GetCurrentProcessId()));
    CHECK(std::filesystem::create_directories(dir));
    Logger::InitFile(dir, "offline-test");
    CHECK(argc==2 && !link.Attach() && !session.Enabled());
    CHECK(link.Present().feed == Flight::Feed::Disconnected);
    auto mock=LoadLibraryExW(std::filesystem::absolute(argv[1]).c_str(),nullptr,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(mock!=nullptr);
    CHECK(link.Attach() && session.Enabled());
    CHECK(link.Present().feed == Flight::Feed::NoPose && link.Present().exports == 777);
    auto get=reinterpret_cast<BYTE*(*)()>(GetProcAddress(mock,"getDataFromCameraToolsBuffer"));
    CHECK(get && get() && IGCS_StartScreenshotSession(1)==1);
    CHECK(get()[85]==0 && get()[86]==0);
    EffectTrack incomplete;
    incomplete.Bind(GetModuleHandleW(nullptr));
    CHECK(!incomplete.Available() && !incomplete.Capture(2,0,true));
    auto& track=link.effects;
    CHECK(track.Available() && !track.Capture(2,0,false));
    CHECK(!track.Capture(2,NAN,true) && track.Capture(2,4,true));
    CHECK(track.Capture(2,0,true) && !track.Capture(2,0,true));
    CHECK(track.Time(0)==0 && track.Time(1)==4 && get()[85]==1 && get()[86]==2);
    track.Tick(2,2,true,true);
    CHECK(get()[89]==0);
    track.Follow(true);
    track.Tick(2,1,true,false);
    CHECK(!get()[89]);
    track.Tick(2,1,true,true);
    track.Tick(2,1,true,true);
    CHECK(get()[89]==1 && get()[90]==1 && get()[91]==0 && get()[92]==25);
    track.Tick(2,4,false,true);
    CHECK(get()[87]==1 && get()[88]==0);
    CHECK(track.Preview(0) && get()[88]==1 && !track.Preview(2));
    track.Tick(3,3,true,true);
    CHECK(!track.Count() && !track.Following());
    for (int i=2;i<64;++i) CHECK(track.Capture(3,float(i),true));
    CHECK(track.Full() && !track.Capture(3,70,true));
    CHECK(get()[85]==1 && get()[86]==64 && get()[84]==83);
    GameData::Camera c{};
    c.matrix.position()={8,12,16};
    c.fov=1.57079633f;
    const auto original=c;
    session.Camera(&c,false,false);
    CHECK(IGCS_StartScreenshotSession(0)==4);
    session.Camera(&c,true,true);
    CHECK(IGCS_StartScreenshotSession(0)==2);
    session.Camera(&c,true,false);
    CHECK(IGCS_StartScreenshotSession(7)==4 && IGCS_StartScreenshotSession(0)==0);
    CHECK(IGCS_StartScreenshotSession(1)==3);
    IGCS_MoveCameraPanorama(1.57079633f);
    IGCS_MoveCameraPanorama(std::numeric_limits<float>::quiet_NaN());
    session.Camera(&c,true,false);
    CHECK(link.Present().feed == Flight::Feed::Sent);
    Frame result;
    std::memcpy(&result,get(),sizeof(result));
    CHECK(result.enabled && result.locked && get()[84]==83);
    CHECK(result.forward.x>.9999 && std::abs(result.degrees-90)<0.001f);
    CHECK(std::abs(result.xyzw[1]-.70710678f)<.0001f && std::abs(result.yaw-1.57079633f)<.0001f);
    IGCS_EndScreenshotSession();
    c=original;
    session.Camera(&c,true,false);
    CHECK(c.forward().z==1 && IGCS_StartScreenshotSession(1)==0);
    IGCS_MoveCameraMultishot(3,-2,60,true);
    IGCS_MoveCameraMultishot(.5f,.5f,-1,false);
    session.Camera(&c,true,false);
    CHECK(c.matrix.c3.xyz()==float3(11.5f,10.5f,16) && std::abs(c.fov-1.04719755f)<.00001f);
    IGCS_MoveCameraMultishot(-2,1,-1,true);
    c=original;session.Camera(&c,true,false);
    CHECK(c.matrix.c3.xyz()==float3(6,13,16));
    c=original;session.Camera(&c,false,false);
    CHECK(c.matrix.c3.xyz()==original.matrix.c3.xyz());
    link.Suspend(true);
    CHECK(IGCS_StartScreenshotSession(1)==4 && !get()[0]);
    CHECK(link.Present().feed == Flight::Feed::Paused && get()[84]==83);
    link.Suspend(false);session.Camera(&c,true,false);
    CHECK(IGCS_StartScreenshotSession(1)==0);
    session.Camera(nullptr,false,false);link.Present();
    CHECK(!get()[0] && IGCS_StartScreenshotSession(1)==1);
    c=original;
    c.matrix.position()={999999,0,0};
    session.Camera(&c,true,false);
    CHECK(IGCS_StartScreenshotSession(1)==0);
    IGCS_MoveCameraMultishot(500,1,65,true);
    session.Camera(&c,true,false);
    CHECK(c.matrix.c3.xyz()==float3(999999,0,0) && c.fov==original.fov);
    CHECK(IGCS_StartScreenshotSession(1)==0);
    link.Shutdown();
    IGCS_MoveCameraPanorama(0.1f);
    IGCS_EndScreenshotSession();
    CHECK(!session.Enabled() && !link.Attach() && !get()[0] && IGCS_StartScreenshotSession(1)==4);
    FreeLibrary(mock);
    Logger::Shutdown();
    std::ifstream log(dir/"log.txt");
    const std::string text((std::istreambuf_iterator<char>(log)), {});
    for(auto marker : {"reason=missing","outcome=attached bytes=84","rejected=1","reason=invalid_pose",
                       "reason=unlocked","connector.close source=unload","reason=occupied",
                       "connector.effects source=connect mask=777 snapshot=1 interpolate=1 mode=opt_in complete=1",
                       "connector.cue source=menu outcome=requested","connector.cue source=switch","reason=duplicate_time"})
        CHECK(text.find(marker)!=text.npos);
    std::cout<<"Connector discovery, 4 real exports, ABI canary, projection, panorama, multishot and teardown passed\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what();return 1;}
