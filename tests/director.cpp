#include "gui/director_controls.h"
#include "core/timeline/timeline.h"
#include "imgui_internal.h"
#ifdef FREECAM_IGCS
#include "gui/connector/connector_link.h"
#endif
#include <fstream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)
std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    CHECK(in);
    return {std::istreambuf_iterator<char>(in), {}};
}
void Log(const fs::path& dir, std::initializer_list<const char*> expected) {
    Logger::Drain();
    auto text = Read(dir/"log.txt");
    for (auto e : expected) if (text.find(e)==text.npos) throw std::runtime_error(e);
    CHECK(text.find(dir.string())==text.npos);
}
struct Rig {
    FreeCamera camera;
    GameData::GameRend rend{};
    GameData::Camera pose{}, player{};
    Timeline timeline{camera};
    Rig() {
        rend.csDebugCam = &pose;
        rend.csPersCam1 = &player;
        player.fov = 1;
        pose.renderDistance = 400;
        camera.Toggle(&rend);
        camera.Update(&rend,0);
    }
    void Tick(float dt=1.f/60, const GameData::ChrIns* chr=nullptr) {
        camera.LoadCameraState(&rend);
        bool applied = timeline.Update(&rend,dt,0,chr);
        camera.Update(&rend,dt,applied,chr);
    }
};
void Orientation(const fs::path& dir) {
    FreeCamera camera;
    GameData::GameRend rend{};
    GameData::Camera pose{}, player{};
    rend.csDebugCam = &pose;
    rend.csPersCam1 = &player;
    player.fov = 1;
    const auto set = [&](float pitch, float roll) {
        const float yaw = 0.53f;
        const float3 forward{std::sin(yaw)*std::cos(pitch), -std::sin(pitch), std::cos(yaw)*std::cos(pitch)};
        const float3 right{std::cos(yaw),0,-std::sin(yaw)};
        const auto up = float3::cross(forward,right);
        player.matrix.c0 = float4(right*std::cos(roll) + up*std::sin(roll),0);
        player.matrix.c1 = float4(up*std::cos(roll) - right*std::sin(roll),0);
        player.matrix.c2 = float4(forward,0);
    };
    auto verify = [&](float roll, bool pole) {
        for (int i=0; i<3; ++i) {
            camera.LoadCameraState(&rend);
            camera.Update(&rend,1.f/60);
            CHECK(pose.matrix == player.matrix);
            const auto view = pose.GetEuler(), actual = camera.GetRotation();
            CHECK(std::abs(actual.roll - (pole ? 0.f : roll)) < 1e-5f);
            CHECK(std::abs(view.roll - actual.roll) < 1e-5f);
            const auto m = actual.toQuaternion().toRotationMatrix();
            CHECK((float3(m.c0.x,m.c1.x,m.c2.x)-pose.right()).length() < 1e-5f);
            CHECK((float3(m.c0.z,m.c1.z,m.c2.z)-pose.forward()).length() < 1e-5f);
        }
    };
    for (float roll : {0.7f,-0.7f}) {
        for (float pitch : {0.4f,1.57079633f,-1.57079633f}) {
            const bool pole = std::abs(pitch)>1.5f;
            set(pitch,roll);
            camera.Toggle(&rend);
            verify(roll,pole);
            camera.Toggle(&rend);
            camera.Toggle(&rend);
            verify(roll,pole);
            set(pitch,-roll);
            camera.AddRollVelocity(1);
            camera.ResetCameraState(&rend);
            verify(-roll,pole);
            camera.Toggle(&rend);
        }
    }
    set(2.2f,0);
    camera.Toggle(&rend);
    verify(0,false);
    camera.SetMovementLocked(true);
    verify(0,false);
    camera.SetMovementLocked(false);
    verify(0,false);
    CHECK(std::abs(camera.GetRotation().pitch-2.2f)<1e-5f);
    for (auto* var:IConVar::allConVars)
        if (std::string_view(var->GetName())=="reset_camera_state") var->SetValueFromString("false");
    const auto retained = pose.matrix;
    camera.Toggle(&rend);
    set(.2f,.4f);
    pose = player;
    camera.Toggle(&rend);
    camera.Update(&rend,1.f/60);
    CHECK(pose.matrix == retained && camera.GetRotation().roll==0);
    Log(dir,{"camera.orientation source=enable outcome=adopted pole=0",
             "camera.orientation source=reset outcome=adopted pole=1 hold_idle=1"});
}
void Shake(const fs::path& dir) {
    Rig rig;
    auto& c=rig.camera;
    auto& t=rig.timeline;
    const auto clean=rig.pose.matrix;
    CHECK(!c.manualShake.enabled && !c.timelineShake.enabled);
    c.manualShake.enabled.SetValue(true);
    auto& trace=c.GetFlightTrace();
    CHECK(trace.Start());
    auto& recorder=c.GetPathRecorder();
    recorder.StartRecord();
    for (int i=0;i<120;++i) {
        rig.Tick();
        CHECK(c.GetCameraState()->matrix==clean && rig.pose.matrix!=clean);
        CHECK(trace.GetSnapshot().last.camera==rig.pose.matrix.c3.xyz());
        CHECK(rig.pose.fov==1);
    }
    recorder.EndRecord();
    CHECK(recorder.GetFramesRecorded()==120);
    recorder.StartPlay();
    for (int i=0;i<120;++i) { rig.Tick(); CHECK(rig.pose.matrix==clean); }
    c.SetMovementLocked(true);
    rig.Tick();
    CHECK(rig.pose.matrix==clean);
    c.timelineShake.enabled.SetValue(true);
    c.timelineShake.seed.SetValue(482);
    t.GetPosTrack().SetInterpolationType(InterpolationType::Linear);
    t.GetPosTrack().AddKeyframe({{0,0,0},0});
    t.GetPosTrack().AddKeyframe({{4,1,1},1});
    matrix4x4 middle;
    for (int rate : {30,60,120}) {
        CHECK(t.Play());
        for (int i=1;i<=rate;++i) {
            rig.Tick(1.f/rate);
            if (i==rate/2) {
                CHECK(c.GetCameraState()->matrix.c3.xyz()==float3(2,.5f,.5f));
                if (rate==30) middle=rig.pose.matrix;
                else CHECK(rig.pose.matrix==middle);
            }
        }
        CHECK(!t.IsPlaying() && t.GetTime()==1);
        CHECK(c.GetCameraState()->matrix.c3.xyz()==float3(4,1,1));
        CHECK(rig.pose.matrix!=c.GetCameraState()->matrix);
    }
    rig.Tick();
    CHECK(rig.pose.matrix.c3.xyz()==float3(4,1,1));
    CHECK(t.Document().position.GetKeyframes().back().data==float3(4,1,1));
    c.SetMovementLocked(false);
    rig.Tick();
    CHECK(rig.pose.matrix!=c.GetCameraState()->matrix);
    c.DisableCamera();
    CHECK(rig.pose.matrix.c3.xyz()==float3(4,1,1));
    Log(dir,{"motion.shake source=manual","source=timeline from=0 to=2","frames=120 rejected=0","source=disable"});
}
void Relative(const fs::path& dir) {
    Rig rig;
    auto& t=rig.timeline;
    GameData::ChrPhysics physics{};
    GameData::ChrModules modules{};
    GameData::ChrIns chr{};
    chr.chrModules=&modules;
    modules.chrPhysics=&physics;
    t.GetFovTrack().SetInterpolationType(InterpolationType::Linear);
    t.GetFovTrack().AddKeyframe({1,0});
    t.GetFovTrack().AddKeyframe({2,2});
    CHECK(t.SetRelative(true) && !t.Play() && t.RelativeIssue());
    t.GetPosTrack().SetInterpolationType(InterpolationType::Linear);
    t.GetPosTrack().AddKeyframe({{0,0,0},0});
    t.GetPosTrack().AddKeyframe({{2,0,0},2});
    CHECK(t.Play() && !t.SetRelative(false));
    physics.localPos={100,50,5};
    rig.Tick(.25f,&chr);
    CHECK(rig.pose.matrix.c3.xyz()==float3(.25f,0,0));
    physics.localPos={100,51,7};
    rig.Tick(.25f,&chr);
    CHECK(rig.pose.matrix.c3.xyz()==float3(.5f,1,2));
    rig.Tick(.25f,&chr);
    CHECK(rig.pose.matrix.c3.xyz()==float3(.75f,1,2));
    auto previous=rig.pose;
    physics.localPos={-156,51,7};
    rig.Tick(.25f,&chr);
    CHECK(!t.IsPlaying() && t.GetTime()==.75f && t.RelativeIssue());
    CHECK(previous.matrix==rig.pose.matrix && previous.fov==rig.pose.fov);
    t.SetTime(0);
    CHECK(t.Play());
    rig.Tick(.25f,&chr);
    CHECK(rig.pose.matrix.c3.xyz()==float3(.25f,0,0));
    modules.chrPhysics=nullptr;
    rig.Tick(.25f,&chr);
    CHECK(!t.IsPlaying() && t.GetTime()==.25f && rig.pose.matrix.c3.xyz()==float3(.25f,0,0));
    CHECK(t.SetRelative(false) && t.Play());
    rig.Tick(.25f);
    CHECK(t.IsPlaying() && rig.pose.matrix.c3.xyz()==float3(.5f,0,0));
    auto& slots=rig.camera.GetCameraStateManager();
    slots.SaveState(&rig.pose,1,rig.camera.GetRotation());
    Input::ReleasedNumkeys selected{1};
    slots.StartLerpBetweenSlots(&rig.pose,selected);
    rig.Tick();
    CHECK(!t.IsPlaying() && t.RelativeIssue());
    CHECK(physics.localPos==float3(-156,51,7));
    Log(dir,{"timeline.relative outcome=anchored", "reason=player_unavailable", "reason=player_discontinuity", "reason=other_playback"});
}
void Damping(const fs::path& dir) {
    Rig rig;
    auto& c=rig.camera;
    auto controls=c.DampingControls();
    CHECK(controls[0].rate==14 && controls[1].rate==1 && controls[2].rate==16);
    controls[1].enabled.SetValue(true);
    for(auto& d:controls) {
        d.rate.SetValueFromString("inf");
        CHECK(d.rate.IsValueDefault());
        d.rate.SetValue(900); CHECK(d.rate==60);
        d.rate.SetValue(-1); CHECK(d.rate==0.1f);
    }
    controls[0].rate.SetValueFromString("nan");
    CHECK(controls[0].rate==14);
    c.AddVelocity({.25f,0,0});
    c.AddRollVelocity(1);
    c.AddZoomVelocity(.1f);
    rig.Tick();
    const auto first=rig.pose;
    rig.Tick();
    CHECK(first.matrix.c3!=rig.pose.matrix.c3 && first.fov!=rig.pose.fov && first.matrix.c0!=rig.pose.matrix.c0);
    c.RequestClearMotion();
    rig.Tick();
    const auto stopped=rig.pose;
    rig.Tick();
    CHECK(stopped.matrix==rig.pose.matrix && stopped.fov==rig.pose.fov);
    controls[2].enabled.SetValue(false);
    c.AddZoomVelocity(.2f);
    rig.Tick();
    const auto zoomed=rig.pose.fov;
    rig.Tick();
    CHECK(zoomed==rig.pose.fov);
    Log(dir,{"reason=nonfinite recovery=default","motion.clear source=menu"});
}
void PadTest(const fs::path& shipped) {
    Input input;
    FreeCamera camera;
    ActionManager actions(input);
    Config cfg;
    CHECK(cfg.Initialize(nullptr,actions));
    auto dir=cfg.GetConfigDirPath();
    auto path=dir/"config.ini";
    CHECK(fs::equivalent(path.parent_path().parent_path().parent_path(),"fixtures"));
    auto load=[&](const std::string& data){
        std::ofstream(path,std::ios::binary)<<data;
        cfg.Reload();
    };
    using enum Pad::Action;
    load(Read(shipped));
    CHECK(cfg.ControllerBindings()==Pad::Layout{});
    load("[freecam]\nfreeze_game = false\n[camera_shake]\ntimeline_enabled = true\ntimeline_seed = 523\n");
    CHECK(cfg.ControllerBindings()==Pad::Layout{} && camera.timelineShake.enabled && camera.timelineShake.seed==523);
    auto defaults=Read(path);
    CHECK(defaults.find("step_frames = DPAD_DOWN")!=defaults.npos);
    input.SetCameraEnabled(true);
    XINPUT_GAMEPAD sample{};
    auto tick=[&](WORD buttons=0) { sample.wButtons=buttons; input.SampleGamepad(&sample); };
    tick(XINPUT_GAMEPAD_Y);
    CHECK(!input.IsGamepadPressed(Reset));
    tick();
    for (size_t i=0; i<std::size(Pad::actions); ++i) {
        auto mask=Pad::buttons[Pad::actions[i].initial].mask;
        tick(mask);
        CHECK(input.IsGamepadJustPressed(Pad::Action(i)));
        tick(mask);
        CHECK(input.IsGamepadPressed(Pad::Action(i)) && !input.IsGamepadJustPressed(Pad::Action(i)));
        tick();
    }
    CHECK(cfg.AssignButton(size_t(Reset),3));
    cfg.Reload("focus");
    CHECK(cfg.ControllerBindings().values[size_t(Sprint)]==4 && cfg.ControllerBindings().values[size_t(Reset)]==3);
    CHECK(camera.timelineShake.enabled && camera.timelineShake.seed==523);
    tick(XINPUT_GAMEPAD_X);
    CHECK(!input.IsGamepadPressed(Reset));
    tick();tick(XINPUT_GAMEPAD_X);
    CHECK(input.IsGamepadJustPressed(Reset));
    input.SampleGamepad(nullptr);
    tick(XINPUT_GAMEPAD_X);
    CHECK(!input.IsGamepadPressed(Reset));
    tick(); input.SetWindowFocused(false); input.SetWindowFocused(true);
    tick(XINPUT_GAMEPAD_X);
    CHECK(!input.IsGamepadPressed(Reset));
    tick(); input.SetEditing(true); input.SetEditing(false);
    tick(XINPUT_GAMEPAD_X);
    CHECK(!input.IsGamepadPressed(Reset));
    CHECK(cfg.AssignButton(size_t(Reset),0));
    cfg.Reload();
    tick(); tick(XINPUT_GAMEPAD_X);
    CHECK(!input.IsGamepadPressed(Reset));
    load("[gamepad]\nmove_down = A\nsprint = INVALID\n");
    tick(); tick(XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_X);
    CHECK(!input.IsGamepadPressed(Up) && !input.IsGamepadPressed(Down) && !input.IsGamepadPressed(Sprint));
    CHECK(cfg.AssignButton(size_t(Down),0));
    tick(); tick(XINPUT_GAMEPAD_A);
    CHECK(input.IsGamepadPressed(Up));
    CHECK(!cfg.AssignButton(size_t(Sprint),99));
    input.StickDeadzone().SetValue(0);
    tick();
    CHECK(input.GetThumbLeft().lengthSquared()==0);
    sample.sThumbLX=32767;sample.bLeftTrigger=255;
    input.SwapSticks().SetValue(true);input.SwapTriggers().SetValue(true);
    tick();
    CHECK(input.GetThumbRight().x==1 && input.GetThumbLeft().x==0 && input.GetRightTrigger()==1);
    input.StickDeadzone().SetValue(1);
    tick();
    CHECK(input.GetThumbRight().lengthSquared()==0);
    Log(dir,{"gamepad.connection","gamepad.edit source=menu outcome=saved action=reset_camera changed=2",
        "gamepad.binding", "outcome=disabled", "reason=invalid_or_conflict"});
}
#ifdef FREECAM_IGCS
void Connector(const fs::path& dir) {
    Rig rig;
    auto& session=CameraLink::session;
    auto& camera=rig.camera;
    CHECK(!session.Enabled());
    session.Enable(true);
    rig.Tick();
    CHECK(session.Start(0)==4);
    camera.SetMovementLocked(true);
    rig.Tick();
    camera.manualShake.enabled.SetValue(true);
    rig.Tick();
    CHECK(session.Start(1)==2);
    camera.manualShake.enabled.SetValue(false);
    camera.timelineShake.enabled.SetValue(true);
    rig.Tick();
    CHECK(session.Start(1)==2);
    camera.timelineShake.enabled.SetValue(false);
    camera.GetPathRecorder().StartRecord();
    rig.Tick();
    CHECK(session.Start(1)==2);
    camera.GetPathRecorder().EndRecord();
    auto& timeline=rig.timeline;
    timeline.GetFovTrack().AddKeyframe({1,.25f});
    CHECK(timeline.Play());
    rig.Tick(.25f);
    CHECK(!timeline.IsPlaying() && session.Start(1)==2);
    rig.Tick();
    auto& trace=camera.GetFlightTrace();
    CHECK(trace.Start());
    const auto clean=rig.pose;
    CHECK(session.Start(1)==0);
    session.Multi(1,2,90,true);
    for (int i=0;i<5;++i) {
        rig.Tick();
        CHECK(rig.pose.matrix.c3.xyz()==float3(1,2,0));
        CHECK(trace.GetSnapshot().last.camera==float3(1,2,0));
        CHECK(camera.GetCameraState()->matrix==clean.matrix && camera.GetCameraState()->fov==clean.fov);
    }
    session.End();
    rig.Tick();
    CHECK(clean.matrix==rig.pose.matrix && rig.pose.fov==clean.fov);
    CHECK(session.Start(0)==0);
    session.Panorama(1);
    rig.Tick();
    CHECK(rig.pose.matrix!=clean.matrix);
    camera.GetPathRecorder().StartRecord();
    rig.Tick();
    CHECK(rig.pose.matrix==clean.matrix);
    camera.GetPathRecorder().EndRecord();
    rig.Tick();
    CHECK(session.Start(0)==0);
    camera.DisableCamera();
    CHECK(!session.Get().enabled && session.Start(1)==1);
    session.Enable(false);
    Log(dir,{"connector.end reason=addon", "connector.end reason=playback", "connector.end reason=camera_unavailable"});
}
#endif
void Panel(const fs::path& dir) {
    Config cfg;
    Input input;
    FreeCamera camera;
    camera.manualShake.enabled.SetValue(true);
    camera.timelineShake.enabled.SetValue(true);
    ImGui::CreateContext();
    auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;
    io.DisplaySize={1280,1600}; io.DeltaTime=1.1f;
    unsigned char* pixels{}; int w{},h{};
    io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    for(auto [width,dpi] : {std::pair{540.f,1.f},{360.f,1.5f},{420.f,2.f},{270.f,2.f}}) {
        ImGui::GetStyle().FontScaleDpi=dpi;
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({width,1550});
        ImGui::Begin("Features and Keybinds");
        ImGui::SetNextItemOpen(true);
        ImHelpers::MotionPanel(camera);
        const auto* window=ImGui::GetCurrentWindow();
        if (window->DC.CursorMaxPos.x > window->WorkRect.Max.x+1)
            throw std::runtime_error("Shake overflow in px " + std::to_string(window->DC.CursorMaxPos.x-window->WorkRect.Max.x));
        ImGui::SetNextItemOpen(true);
        ImHelpers::GamepadPanel(cfg,input);
        CHECK(window->DC.CursorMaxPos.x <= window->WorkRect.Max.x+1);
        ImGui::End();
        ImGui::Render();
    }
    ImGui::DestroyContext();
    Log(dir,{"panel=Features/Shake+Damping","panel=Keybinds/Controller","dpi=2.00 narrow=1"});
}
}
void DirectorTest(std::string_view test, const std::filesystem::path& dir, const std::filesystem::path& config) {
    if (test=="director-shake") Shake(dir);
    else if (test=="director-orientation") Orientation(dir);
    else if (test=="director-relative") Relative(dir);
    else if (test=="director-damping") Damping(dir);
    else if (test=="director-pad") PadTest(config);
    else if (test=="director-ui") Panel(dir);
#ifdef FREECAM_IGCS
    else if (test=="director-connector") Connector(dir);
#endif
    else throw std::runtime_error("Unregistered director test");
}
