#include <algorithm>
#include <iostream>
#include "gui/capture/capture_panel.h"
#include "gui/capture/buffers.h"
#include <stdexcept>
using namespace CaptureSize;
using namespace std::chrono_literals;
struct Fake final : Backend {
    Window win{{77,39,1936,1119},{1920,1080},0,0};
    bool readable=true, accept=true;
    int calls=0;
    bool Inspect(uintptr_t id,Window& out) override {out=win;return id==3 && readable;}
    bool Resize(uintptr_t id,Rect rect) override {
        ++calls;
        if(!accept || id!=3) return false;
        win.outer=rect;
        win.client={rect.w-16,rect.h-39};
        return true;
    }
};
#define CHECK(c) do { if(!(c)) throw std::runtime_error(#c); } while(0)
int main() try {
    const auto dir = std::filesystem::current_path() / "evidence" / ("capture-" + std::to_string(GetCurrentProcessId()));
    CHECK(std::filesystem::create_directories(dir));
    Logger::InitFile(dir, "offline-test");
    DXGI_SWAP_CHAIN_DESC1 d{};
    CHECK(!Overlay::UsableBuffers(d));
    d.Width=3840; d.Height=2160; d.SampleDesc.Count=1; d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    for (unsigned count : {0u,1u,2u,3u,4u,16u,17u}) {
        d.BufferCount = count;
        CHECK(Overlay::UsableBuffers(d) == (count>=2 && count<=16));
        CHECK(!Overlay::UsableFrame(count,count,true));
        CHECK(!Overlay::UsableFrame(0,count,false));
    }
    d.BufferCount=3;
    CHECK(Overlay::UsableFrame(2,3,true) && !Overlay::UsableFrame(2,2,true));
    d.Format=DXGI_FORMAT_UNKNOWN;
    CHECK(!Overlay::UsableBuffers(d));
    ImGui::CreateContext();
    auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;
    io.DisplaySize={1280,1024}; io.DeltaTime=1.1f;
    unsigned char* pixels{}; int width{},height{};
    io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
    for (float dpi : {1.f,1.5f}) {
        ImGui::GetStyle().FontScaleDpi=dpi;
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({450 / dpi,800});
        ImGui::Begin("Features");
        ImGui::SetNextItemOpen(true);
        control.Draw();
        ImGui::End();
        ImGui::Render();
    }
    ImGui::DestroyContext();
    auto t=Clock::now();
    for(int i=0;i<4;i++) for(int mode=0;mode<7;++mode) {
        Fake api;
        auto initial=api.win;
        Session s;
        Target target{3,{1920,1080},true,1,t};
        s.Update(api,target,t,i);
        CHECK(s.View().stage==Stage::Waiting && api.win.client==presets[i]);
        s.Update(api,target,t+60ms,-1);
        CHECK(s.View().stage==Stage::Waiting);
        if(mode==0) {
            target.observed=t+5s;
            s.Update(api,target,t+5s,-1);
        } else {
            target.buffer=presets[i];
            ++target.frame;
            s.Update(api,target,t+100ms,-1);
            CHECK(s.View().stage==Stage::Confirm);
            if(mode==1) {
                target.observed=t+16s;
                s.Update(api,target,t+16s,int(Command::Keep));
            } else {
                s.Update(api,target,t+200ms,int(Command::Keep));
                CHECK(s.View().stage==Stage::Active);
                if(mode==2) s.Shutdown(api,t+400ms);
                if(mode==3) s.Update(api,target,t+3s,-1);
                if(mode==4) s.Update(api,target,t+400ms,int(Command::Restore));
                if(mode==5) {
                    target.buffer={};
                    s.Update(api,target,t+400ms,-1);
                }
                if(mode==6) {
                    api.accept=false;
                    s.Update(api,target,t+400ms,int(Command::Restore));
                    s.Update(api,target,t+3s,-1);
                    s.Update(api,target,t+6s,-1);
                    CHECK(s.View().stage==Stage::RestoreFailed);
                    api.accept=true;
                    s.Update(api,target,t+7s,int(Command::Restore));
                }
            }
        }
        s.Update(api,target,t+18s,-1);
        CHECK(s.View().stage==Stage::Ready);
        CHECK(api.win.outer==initial.outer && api.win.client==initial.client);
        Logger::Drain();
    }
    CHECK(!ValidSize({INT_MAX,INT_MAX}) && !ValidSize({8192,4320}) && !ValidSize({1920,0}));
    CHECK(!ValidSize({640,2000}) && !ValidSize({8180,360}) && Large({5120,2160}));
    for (Size custom : {Size{3440,1440},Size{5120,1440},Size{7680,2160},Size{1080,1920}}) {
        Fake window;
        Session trial;
        const auto initial=window.win;
        trial.Update(window,{3,{1920,1080},true,1,t},t,Custom,custom);
        CHECK(window.win.client==custom);
        trial.Update(window,{3,custom,true,2,t+1s},t+1s,-1);
        CHECK(trial.View().stage==Stage::Confirm);
        trial.Update(window,{3,custom,true,3,t+16s},t+16s,-1);
        CHECK(window.win.outer==initial.outer);
    }
    GameData::Camera debug{};
    debug.renderDistance=800;
    float original[2]={16.f/9,.1f};
    std::memcpy(debug.pad3,original,sizeof(original));
    CaptureProjection::Control lens;
    lens.fit=lens.closeUp=true;
    lens.Observe(3440,1440,100);
    CHECK(lens.Ratio(99)==0 && lens.Ratio(1600)==3440.f/1440 && lens.Ratio(1601)==0);
    lens.Observe(8192,4050,101);
    CHECK(lens.Ratio(102)==8192.f/4050);
    lens.Observe(8193,4050,103);
    CHECK(lens.Ratio(104)==0);
    lens.Observe(3440,1440,lens.Now());
    CHECK(!lens.Apply(debug));
    lens.supported=true;
    CHECK(lens.Apply(debug));
    float result[2]{};
    std::memcpy(result,debug.pad3,sizeof(result));
    CHECK(result[0]==3440.f/1440 && result[1]==.02f && debug.renderDistance==800);
    debug.renderDistance=.01f;
    CHECK(!lens.Apply(debug) && lens.rejected==1);
    Fake api;
    Session s;
    Target target{3,{1920,1080},false,1,t};
    s.Update(api,target,t,2);
    target.windowed=true;
    s.Update(api,target,t+3s,2);
    s.Update(api,target,t,4);
    api.readable=false;
    s.Update(api,target,t,1);
    CHECK(!api.calls);
    api.readable=true;api.accept=false;
    s.Update(api,target,t,3);
    CHECK(api.calls==1 && s.View().stage==Stage::Ready);
    Logger::Shutdown();
    std::ifstream log(dir / "log.txt");
    const std::string text((std::istreambuf_iterator<char>(log)), {});
    for (auto event : {"panel=Features/CaptureResolution", "capture.verify outcome=matched",
        "capture.verify outcome=timeout","capture.restore outcome=verified","capture.restore outcome=unconfirmed",
        "capture.request source=menu outcome=rejected","capture.restore source=unload","capture.size source=menu custom=1","reason=dimensions"})
        CHECK(text.find(event) != text.npos);
    std::cout << "4 presets, 4 custom sizes, projection and restore paths passed\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what();return 1;}
