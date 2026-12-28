#include "core/timeline/sequence_library.h"
#include "core/free_camera.h"
#include "gui/timeline/sequence_panel.h"
#include "gui/timeline/keyframes_editor.h"
#include <fstream>
#include <stdexcept>
#include <limits>

namespace {
namespace fs = std::filesystem;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)
constexpr auto header = "FCSEQ 1\nduration 30\nmodes linear catmull linear\nmotion 1 smooth\n";
const std::string fixture = std::string(header) +
    "p 0 0 -1 0\np 0.125 10 2 3\np 2 12 2 3\nr 1 0 0 0 1\nr 3 0 0 0 -1\nf 0.25 1\nf 4 2\nend\n";
std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    CHECK(in);
    return {std::istreambuf_iterator<char>(in), {}};
}
void CheckLog(const fs::path& dir, std::initializer_list<const char*> expected) {
    Logger::Drain();
    auto log = Read(dir / "log.txt");
    for (auto e : expected) if (log.find(e) == log.npos) throw std::runtime_error(e);
    CHECK(log.find(dir.string()) == log.npos && log.find("Shot_PRIVATE") == log.npos);
}
Sequence Fixture() {
    Sequence s;
    std::string error;
    CHECK(Fcseq::Parse(fixture, s, error));
    return s;
}
void Format() {
    auto s = Fixture();
    std::string bytes, error;
    CHECK(s.Count() == 7 && s.ease == Ease::Smooth && s.constantSpeed && s.LastTime() == 4);
    CHECK(Fcseq::Encode(s, bytes) && bytes == fixture);
    std::string crlf;
    for (char c : bytes) { if (c == '\n') crlf += '\r'; crlf += c; }
    CHECK(Fcseq::Parse(crlf, s, error) && Fcseq::Encode(s, bytes) && bytes == fixture);
    CHECK(Fcseq::Parse(fixture.substr(0, fixture.size()-1), s, error));
    CHECK(s.position.AddKeyframe({{1e-8f, -23.145878f, 900000}, 0.12501f}));
    CHECK(s.rotation.AddKeyframe({EulerAngles(0.55f,-0.87f,1.14f).toQuaternion(), 1.65f}));
    CHECK(Fcseq::Encode(s, bytes));
    Sequence copy;
    CHECK(Fcseq::Parse(bytes, copy, error));
    CHECK(copy.position.GetKeyframes()[2].data == s.position.GetKeyframes()[2].data);
    CHECK(copy.rotation.GetKeyframes()[1].data == s.rotation.GetKeyframes()[1].data);
    CHECK(Fcseq::Parse(std::string(header)+"end\n", s, error) && s.Count() == 0);
}
void Invalid() {
    auto s = Fixture();
    std::string error, original;
    CHECK(Fcseq::Encode(s, original));
    auto reject = [&](std::string data) {
        CHECK(!Fcseq::Parse(data, s, error) && !error.empty());
        std::string after;
        CHECK(Fcseq::Encode(s, after) && after == original);
    };
    for (auto row : {"p 0 1 2", "p 0 nan 0 0", "p 1 1000001 1 1", "r 1 0 0 0 0", "r 1 0 0 0 1.01",
        "f 1 inf", "f 1 0", "f 1 3.14", "f 1 1\nf 1 2", "p -1 1 2 3", "r 31 1 0 0 0",
        "p 2 1 2 3\np 1 1 2 3", "r 1 1 0 0 0\np 2 0 0 0", "f 2  1", "f\t2 1", "f 2 1,1", "f 0 1x"})
        reject(std::string(header) + row + "\nend\n");
    for (auto token : {"FCSEQ 1", "duration 30", "linear", "motion 1", "smooth", "end"}) {
        auto changed = fixture;
        changed.replace(changed.find(token), strlen(token), "bad");
        reject(changed);
    }
    reject(fixture + "end\n");
    reject(fixture + "\n");
    reject(fixture.substr(0, fixture.size() - 4));
    reject(std::string(Fcseq::MaxBytes + 1, 'x'));
    reject(std::string(header) + std::string("f 1 1\0x", 7) + "\nend");
    for (auto name : {"", "a b", "aux", "com1", "LPT9", "../path", "foo.", "A:B", "one.fcseq", "aa\\b"})
        CHECK(!Fcseq::SafeName(name));
    CHECK(Fcseq::SafeName("a_B-0123") && Fcseq::SafeName(std::string(40,'a')) && !Fcseq::SafeName(std::string(41,'a')));
}
void Files(const fs::path& dir) {
    FreeCamera camera;
    Timeline timeline(camera);
    SequenceLibrary lib(timeline);
    lib.SetDirectory(dir);
    CHECK(lib.Refresh() && lib.Files().empty());
    CHECK(timeline.Replace(Fixture()) && lib.Dirty());
    CHECK(lib.SaveAs("Shot_PRIVATE") && !lib.Dirty());
    const auto path = dir / "Sequences" / "Shot_PRIVATE.fcseq";
    CHECK(Read(path) == fixture && !lib.SaveAs("SHOT_private"));
    timeline.GetFovTrack().SelectAll();
    timeline.DeleteSelectedKeyframes();
    CHECK(lib.Dirty() && !lib.New() && !lib.Load("Shot_PRIVATE"));
    CHECK(lib.SaveAs("Second") && lib.Files().size() == 2 && Read(path) == fixture);
    CHECK(timeline.SetMotion(false, Ease::Out) && lib.Save());
    CHECK(!lib.Dirty() && lib.New() && timeline.Document().Count() == 0);
    CHECK(lib.Load("Second") && !timeline.Document().constantSpeed && timeline.Document().ease == Ease::Out);
    CHECK(timeline.Document().fov.GetKeyframes().empty());
    timeline.SetTime(2);
    timeline.SelectAllKeyframes();
    CHECK(lib.Load("Shot_PRIVATE") && timeline.GetTime() == 0 && timeline.Document().Count() == 7);
    for (auto& k : timeline.GetPosTrack().GetKeyframes()) CHECK(!k.is_selected);
    CHECK(timeline.Play());
    CHECK(!lib.New(true) && !lib.Load("Second", true) && !lib.Save() && !lib.SaveAs("Fail") && !lib.Refresh());
    CHECK(!timeline.SetMaxTime(10) && !timeline.SetMotion(false,Ease::In) && !timeline.Replace({}));
    timeline.StopPlay();
    std::ofstream(dir / "Sequences" / "External.fcseq", std::ios::binary) << fixture;
    CHECK(lib.Files().size() == 2 && lib.Refresh() && lib.Files().size() == 3);
    CHECK(lib.Load("External"));
    CheckLog(dir, {"action=save_as outcome=success", "action=save outcome=success", "action=load outcome=success",
        "action=new outcome=rejected", "limit=256", "ms="});
}
void Protection(const fs::path& dir) {
    FreeCamera camera;
    Timeline timeline(camera);
    SequenceLibrary lib(timeline);
    lib.SetDirectory(dir);
    CHECK(timeline.Replace(Fixture()) && lib.SaveAs("Shot_PRIVATE"));
    auto folder = dir / "Sequences";
    const auto path = folder / "Shot_PRIVATE.fcseq";
    CHECK(timeline.SetMotion(false, Ease::Linear));
    timeline.SetTime(2);
    for (std::string content : {"foreign", "FCSEQ 2\nend\n", "FCSEQ 1\nend"}) {
        std::ofstream(path, std::ios::binary) << content;
        CHECK(!lib.Save() && !lib.SaveAs("Shot_PRIVATE") && !lib.Load("Shot_PRIVATE", true));
        CHECK(lib.Name() == "Shot_PRIVATE" && lib.Dirty() && timeline.GetTime() == 2);
        CHECK(Read(path) == content && timeline.Document().Count() == 7);
    }
    std::ofstream(path, std::ios::binary) << fixture;
    CHECK(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY));
    CHECK(!lib.Save() && Read(path) == fixture);
    CHECK(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL));
    fs::create_hard_link(path, folder / "alias.fcseq");
    CHECK(!lib.Save() && !lib.Load("alias", true) && Read(path) == fixture);
    fs::rename(path, folder / "renamed.fcseq");
    std::ofstream(path, std::ios::binary) << fixture;
    CHECK(!lib.Save() && Read(path) == fixture);
    CHECK(!lib.SaveAs("..") && !lib.Load("CON", true));
    fs::create_directory(folder / "bad.fcseq");
    CHECK(!lib.SaveAs("bad") && !lib.Load("bad", true));
    CHECK(lib.Load("Shot_PRIVATE", true));
    HANDLE held = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    CHECK(timeline.SetMaxTime(10) && !lib.Save() && lib.Dirty());
    CloseHandle(held);
    CHECK(Read(path) == fixture);
    CHECK(lib.Save() && !lib.Dirty());
    for (const auto& file : fs::directory_iterator(folder)) CHECK(file.path().extension() != ".tmp");
    CheckLog(dir, {"action=save outcome=rejected", "File changed externally", "Expected FCSEQ 1"});
}

struct Stage {
    FreeCamera camera;
    Timeline timeline{camera};
    GameData::GameRend rend{};
    GameData::Camera pose{};
    Stage() { rend.csDebugCam = &pose; pose.fov = 1; }
};
void Transport(const fs::path& dir) {
    Stage s;
    auto& t=s.timeline;
    using R=Timeline::Repeat;
    CHECK(t.Replace(Fixture()));
    const auto revision=t.Revision();
    CHECK(!t.Configure(R::Once,NAN,0) && !t.Configure(R::Loop,4.1f,0));
    CHECK(!t.Configure(R(7),1,0) && !t.Configure(R::Once,1,11));
    CHECK(t.Configure(R::Loop,2,1) && t.Play());
    CHECK(!t.Configure(R::Once,1,0));
    CHECK(t.Update(&s.rend,.75f) && t.GetTime()==0 && t.Remaining()==.25f);
    CHECK(t.Update(&s.rend,.75f) && t.GetTime()==1 && t.Remaining()==0);
    CHECK(t.Update(&s.rend,401.5f) && t.GetTime()==0 && t.IsPlaying());
    t.StopPlay();
    CHECK(t.Configure(R::PingPong,1,0) && t.Play());
    CHECK(t.Update(&s.rend,4) && t.GetTime()==4);
    CHECK(t.Update(&s.rend,.25f) && t.GetTime()==3.75f);
    t.StopPlay();
    CHECK(t.Play() && t.Update(&s.rend,.25f) && t.GetTime()==3.5f);
    CHECK(t.Update(&s.rend,11.5f) && t.GetTime()==0);
    t.StopPlay();
    CHECK(t.Configure(R::Reverse,.5f,1) && t.Play());
    CHECK(t.Update(&s.rend,2) && t.GetTime()==3.5f);
    CHECK(t.Update(&s.rend,7) && !t.IsPlaying() && t.GetTime()==0);
    CHECK(t.Configure(R::Once,1,0) && t.Play());
    CHECK(t.Update(&s.rend,5) && t.GetTime()==4 && !t.IsPlaying());
    CHECK(t.Revision()==revision);
    CheckLog(dir,{"timeline.transport source=sequencer outcome=rejected","turns=201","direction=-1","hold_s=1.00"});
}
void Motion(const fs::path& dir) {
    Stage stage;
    auto& t = stage.timeline;
    Sequence path;
    path.position.SetInterpolationType(InterpolationType::Linear);
    path.position.AddKeyframe({{0,0,0},0});
    path.position.AddKeyframe({{9,0,0},0.1f});
    path.position.AddKeyframe({{10,0,0},1});
    path.position.AddKeyframe({{10,0,0},1.5f});
    path.position.AddKeyframe({{0,0,0},2});
    path.rotation.AddKeyframe({Quaternion(),0});
    path.rotation.AddKeyframe({Quaternion(0,0,0,-1),2});
    path.fov.SetInterpolationType(InterpolationType::Linear);
    path.fov.AddKeyframe({1,0.5f});
    path.fov.AddKeyframe({2,1.5f});
    path.constantSpeed = true;
    CHECK(t.Replace(path));
    for (int fps : {30,60,120}) {
        CHECK(t.Play());
        for (int frame = 1; frame <= 2*fps; ++frame) {
            CHECK(t.Update(&stage.rend, 1.f/fps));
            const float s = float(frame)/fps;
            const float expected = s < 1 ? 10*s : s < 1.5f ? 10 : 10 - (s-1.5f)*20;
            CHECK(std::abs(stage.pose.matrix.c3.x - expected) < 0.00002f);
            CHECK(std::abs(stage.pose.fov - std::clamp(s+0.5f,1.f,2.f)) < 0.00001f);
            CHECK(stage.pose.forward() == float3::forward());
        }
        CHECK(!t.IsPlaying() && t.GetTime() == 2 && stage.pose.matrix.c3.x == 0);
    }
    // At 0.25 s the two-second position track is 1/8 through its full interval.
    // The FOV track does not start until 0.5 s.
    for (auto [ease,value] : {std::pair{Ease::Linear, 0.25f}, {Ease::In,0.03125f}, {Ease::Out,0.46875f}, {Ease::Smooth,0.0859375f}}) {
        CHECK(t.SetMotion(true,ease) && t.Play());
        CHECK(t.Update(&stage.rend, 0.25f));
        CHECK(std::abs(stage.pose.matrix.c3.x-10*value) < 1e-5f && stage.pose.fov == 1);
        t.StopPlay();
        t.SetTime(0);
    }
    Sequence curved;
    curved.constantSpeed = true;
    curved.position.AddKeyframe({{0,0,0},0});
    curved.position.AddKeyframe({{1,1,0},0.9f});
    curved.position.AddKeyframe({{3,2,0},1});
    CHECK(t.Replace(curved) && t.Play());
    float3 prev{};
    for (int i=0;i<60;++i) {
        CHECK(t.Update(&stage.rend, 1.f/60));
        const auto p = stage.pose.matrix.c3.xyz();
        CHECK(std::abs((p-prev).length()-0.061f) < 0.002f);
        prev = p;
    }
    CHECK(!t.IsPlaying() && prev == float3(3,2,0));
    curved.position.AddKeyframe({{3,2,0},2});
    curved.position.AddKeyframe({{-3,2,0},3});
    CHECK(t.Replace(curved) && t.Play() && t.Update(&stage.rend,1.5f));
    CHECK(stage.pose.matrix.c3.xyz() == float3(3,2,0));
    CHECK(t.Update(&stage.rend,3.0f) && !t.IsPlaying());
    CheckLog(dir, {"constant=1", "arc_samples=129", "prepare_ms=", "frames=240", "timeline.motion", "reason=overshoot"});
}

void Camera(const fs::path& dir) {
    Stage s;
    auto& t = s.timeline;
    s.pose.matrix.c3 = {9,8,7,1};
    CHECK(!t.Play());
    CHECK(t.GetFovTrack().AddKeyframe({2,1}));
    const auto basis = s.pose.matrix;
    CHECK(t.Play() && t.Update(&s.rend,1) && s.pose.fov == 2 && s.pose.matrix == basis);
    for (float pitch : {0.5f, 1.57079633f, -1.57079633f, 2.0f}) {
        Sequence r;
        auto q = EulerAngles(0.7f,pitch,0.4f).toQuaternion();
        r.rotation.AddKeyframe({q,0});
        r.rotation.AddKeyframe({{-q.x,-q.y,-q.z,-q.w},1});
        CHECK(t.Replace(r) && t.Play() && t.Update(&s.rend,0.5f));
        const float3 forward{std::sin(0.7f)*std::cos(pitch),-std::sin(pitch),std::cos(0.7f)*std::cos(pitch)};
        CHECK((s.pose.forward()-forward).length() < 1e-5f && s.pose.fov == 2 && s.pose.matrix.c3 == basis.c3);
        CHECK(t.Update(&s.rend,0.5f) && t.SyncEditor());
        const auto captured = t.GetRotTrack().GetData();
        CHECK(std::abs(std::abs(q.x*captured.x+q.y*captured.y+q.z*captured.z+q.w*captured.w)-1) < 1e-5f);
    }
    CHECK(t.Play() && !t.Update(&s.rend,NAN) && !t.IsPlaying());
    CHECK(t.Play());
    t.Deactivate();
    CHECK(!t.SyncEditor() && !t.IsPlaying());
    CheckLog(dir, {"reason=invalid_delta","reason=freecam_off","reason=busy_empty_or_invalid"});
}

void Edit() {
    Stage s;
    auto& t = s.timeline;
    CHECK(t.Replace(Fixture()));
    CHECK(!t.SetMaxTime(3) && !t.SetMaxTime(INFINITY) && !t.SetMaxTime(3601));
    t.SetTime(25);
    CHECK(t.SetMaxTime(6) && t.GetTime() == 6);
    t.SetTime(NAN);
    CHECK(t.GetTime() == 6);
    auto& fov = t.GetFovTrack();
    CHECK(!fov.AddKeyframe({1,NAN}) && !fov.AddKeyframe({INFINITY,1}));
    CHECK(fov.AddKeyframe({1.8f,4}) && fov.GetKeyframes().size()==2);
    fov.Select(0,true);
    CHECK(!fov.MoveSelected(6,[](float) { return 4.f; }));
    CHECK(fov.GetKeyframes().front().time == 0.25f);
    TimelineConfig config;
    config.snap_enabled=false;
    CHECK(KeyframesEditor<float>::Move(fov,50,6,config) && fov.GetKeyframes().front().time==0.75f);
    CHECK(!t.Update(&s.rend,0) && t.SyncEditor());
    t.Preview(2.f);
    CHECK(s.pose.fov == 1 && !t.Update(&s.rend,0) && s.pose.fov == 2);
    t.Preview(1.f);
    CHECK(t.Replace({}) && !t.Update(&s.rend,0) && s.pose.fov == 2);
    CHECK(t.SyncEditor() && t.AddAllKeyframes(0) && t.Document().Count() == 3);
    CHECK(t.Play() && !t.AddAllKeyframes(2));
    t.SelectAllKeyframes();
    t.DeleteSelectedKeyframes();
    CHECK(t.Document().Count() == 3);
}
void Capacity() {
    SequenceMotion motion;
    auto& s = motion.shot;
    s.duration = 3600;
    s.constantSpeed = true;
    for (size_t i=0; i<18000; ++i) {
        const float time = i*0.2f;
        CHECK(s.position.AddKeyframe({{float(i),0,0},time}));
        CHECK(s.rotation.AddKeyframe({Quaternion(),time}));
        CHECK(s.fov.AddKeyframe({1,time}));
    }
    CHECK(s.Count() == 54000 && !s.position.AddKeyframe({float3{},3600}));
    std::string bytes,error;
    CHECK(Fcseq::Encode(s,bytes));
    Sequence copy;
    CHECK(Fcseq::Parse(bytes,copy,error) && copy.Count() == s.Count());
    bytes.insert(bytes.size()-4,"f 3600 1\n");
    CHECK(!Fcseq::Parse(bytes,copy,error));
    motion.Prepare();
    CHECK(motion.Samples()==17999*64+1);
    CHECK(std::abs(motion.Position(1800).x-9000) < 0.01f);
}
void Panel(const fs::path& dir) {
    Stage s;
    SequencePanel panel(s.timeline);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1280,1440};
    io.DeltaTime = 1.1f;
    unsigned char* pixels{};
    int w{},h{};
    io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    bool visible = false;
    for (float dpi : {1.f,1.5f,2.f}) {
        ImGui::GetStyle().FontScaleDpi = dpi;
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({540/dpi,1050});
        ImGui::Begin("Sequencer");
        panel.Draw(dir,visible);
        ImGui::End();
        ImGui::Render();
    }
    ImGui::DestroyContext();
    CheckLog(dir, {"panel=Sequencer/Library+Motion","panel=Sequencer/Playback","dpi=2.00 narrow=1","action=refresh"});
    auto log=Read(dir/"log.txt");
    CHECK(log.find("action=refresh")==log.rfind("action=refresh"));
}
void Blender(const fs::path& file) {
    auto bytes=Read(file);
    Sequence shot;
    std::string error;
    CHECK(Fcseq::Parse(bytes,shot,error) && shot.Count()==183);
    Stage s;
    CHECK(s.timeline.Replace(shot) && s.timeline.Play() && s.timeline.Update(&s.rend,0));
    CHECK(s.pose.matrix.c3.xyz()==float3(1,3,2) && (s.pose.forward()-float3::forward()).length()<1e-5f);
    CHECK(std::abs(s.pose.fov - 2*std::atan(36.f*9/16/100)) < 1e-5f);
    CHECK(s.timeline.Update(&s.rend,3));
    CHECK(s.pose.matrix.c3.xyz()==float3(9,3,2) && std::abs(s.pose.forward().x-std::sin(0.7f))<1e-5f);
    CHECK(Fcseq::Encode(shot,bytes) && Fcseq::Parse(bytes,shot,error) && shot.Count()==183);
}
}

void SequencerTest(std::string_view test, const std::filesystem::path& dir) {
    if (test == "sequence-format") Format();
    else if (test == "sequence-validation") Invalid();
    else if (test == "sequence-files") Files(dir);
    else if (test == "sequence-protection") Protection(dir);
    else if (test == "sequence-motion") Motion(dir);
    else if (test == "sequence-transport") Transport(dir);
    else if (test == "sequence-camera") Camera(dir);
    else if (test == "sequence-edit") Edit();
    else if (test == "sequence-capacity") Capacity();
    else if (test == "sequence-panel") Panel(dir);
    else if (test == "sequence-blender") Blender(dir);
    else throw std::runtime_error("Unregistered sequencer test");
}
