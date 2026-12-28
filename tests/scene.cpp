#include "gui/capture/scene_probe.h"
#include "core/free_camera.h"
#include "core/timeline/timeline.h"
#include <array>
#include <fstream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace Flight;
using namespace std::chrono_literals;
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)
using Rows = std::vector<std::vector<std::string>>;
void Log(const fs::path& dir, std::initializer_list<const char*> expected) {
    Logger::Drain();
    std::ifstream in(dir / "log.txt");
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    for (auto e : expected) if (text.find(e) == text.npos) throw std::runtime_error(e);
    CHECK(text.find(dir.string()) == text.npos && text.find("camera_raw") == text.npos);
}
Rows Export(FlightTrace& t, const fs::path& dir) {
    t.Stop();
    CHECK(t.RequestExport());
    t.ExportPending(dir);
    std::ifstream in(dir / "flight-0001.csv");
    Rows rows;
    std::string line;
    while (std::getline(in, line)) {
        auto& row = rows.emplace_back();
        for (size_t i = 0;;) {
            const auto next = line.find(',', i);
            row.push_back(line.substr(i, next - i));
            if (next == line.npos) break;
            i = next + 1;
        }
        CHECK(row.size() == 87);
    }
    CHECK(rows.size() == t.GetSnapshot().count + 1 && rows[0][41] == "freeze_changed" &&
        rows[0][42] == "trace_id" && rows[0][77] == "edge_mean" &&
        rows[0][78] == "block_origin_x" && rows[0][83] == "camera_in_player_block_z" &&
        rows[0][84] == "tile_delta_x" && rows[0][85] == "tile_delta_z" && rows[0].back() == "scenery_mask");
    return rows;
}

void World(const fs::path& dir) {
    struct WorldFixture {
        GameData::WorldChrMan world{};
        std::byte padding[0x1F218 - sizeof(GameData::WorldChrMan)]{};
        uintptr_t first{0x10000}, last{0x10050}, end{0x10100};
        unsigned nearBudget{3}, farBudget{7};
    } fixture;
    static_assert(offsetof(WorldFixture, first) == 0x1F218 && offsetof(WorldFixture, nearBudget) == 0x1F230);
    auto* world = &fixture;
    const auto address = reinterpret_cast<uintptr_t>(&world);
    GameData::Camera camera{};
    const float lens[] = {1.777f, .05f};
    std::memcpy(camera.pad3, lens, sizeof(lens));
    camera.renderDistance = 400;
    const auto unsupported = Observe(Build::Unsupported, &camera, nullptr, address);
    CHECK(!unsupported.actors && !unsupported.nearPlane && !unsupported.aspect);
    FlightTrace t{[] { return Build::Ww2720; }};
    CHECK(t.Start());
    auto sample = [&] {
        t.Record(&camera, nullptr, {}, FlightTrace::Clock::now(), address);
        return t.GetSnapshot().last;
    };
    auto a = sample();
    CHECK(a.actors && a.actors->priorityCount == 10 && a.aspect == lens[0] && a.nearPlane == .05f);
    t.SelectTopic(Topic::Detail);
    CHECK(t.Mark());
    t.SelectTopic(Topic::Occlusion);
    CHECK(t.Mark());
    fixture.last += 8;
    CHECK(sample().actors->priorityCount == 11);
    t.SelectTopic(Topic::Detail);
    CHECK(t.GetSnapshot().second && t.Mark());
    t.SelectTopic(Topic::Occlusion);
    CHECK(t.Mark());
    fixture.end = fixture.first;
    std::memset(camera.pad3, 0xff, 8);
    a = sample();
    CHECK(!a.actors && a.actorReadFailed && !a.nearPlane && !a.aspect);
    fixture.end = fixture.last + 1;
    CHECK(sample().actorReadFailed);
    fixture.end = fixture.last;
    fixture.nearBudget = UINT_MAX;
    CHECK(sample().actorReadFailed);
    world = reinterpret_cast<WorldFixture*>(uintptr_t{1});
    CHECK(sample().actorReadFailed);
    auto rows = Export(t, dir);
    CHECK(rows[1][32] == "low_detail|obscured" && rows[2][32] == "high_detail|revealed");
    for (size_t i = 78; i < 87; ++i) CHECK(rows[1][i].empty());
    CHECK(rows[1][45] == "10" && rows[1][46] == "3" && rows[1][47] == "7");
    CHECK(rows[3][45].empty() && rows[3][48] == "1");
    Log(dir, {"trace.context id=1 actors=2 actor_invalid=4 count_changes=1 valid_projection=2",
              "event=low_detail", "event=revealed", "topic=Occlusion"});
}

void Cues(const fs::path& dir, bool light) {
    FreeCamera camera;
    Timeline timeline(camera);
    GameData::GameRend rend{};
    GameData::Camera pose{}, player{};
    player.fov = 1;
    rend.csDebugCam = &pose;
    rend.csPersCam1 = &player;
    camera.Toggle(&rend);
    Sequence sequence;
    sequence.constantSpeed = true;
    sequence.ease = Ease::In;
    CHECK(sequence.position.AddKeyframe({{0,0,0},0}) && sequence.position.AddKeyframe({{4,0,0},2}));
    CHECK(sequence.fov.AddKeyframe({1,0}) && sequence.fov.AddKeyframe({2,1}));
    CHECK(timeline.Replace(sequence));
    auto& t = camera.GetFlightTrace();
    t.SelectTopic(light ? Topic::Lighting : Topic::Effects);
    CHECK(t.Start() && timeline.Play());
    auto tick = [&](float dt, Day day = {true,false,2000}) {
        camera.LoadCameraState(&rend);
        const bool active = timeline.Update(&rend, dt);
        camera.Update(&rend, dt, active, nullptr, day);
        return t.GetSnapshot().last;
    };
    CHECK(tick(0).flags.timing.run == 1 && t.Mark());
    const auto mid = tick(1, {true,true,2000});
    CHECK(mid.flags.timing.time == 1 && mid.flags.timing.position == .5f && !mid.flags.timing.rotation);
    CHECK(mid.flags.timing.lens == 1 && mid.flags.timing.constantSpeed);
    CHECK(mid.fovRadians == 2 && mid.camera && std::abs(mid.camera->x-1) < .001f);
    CHECK(tick(2).flags.timing.time == 2 && !timeline.IsPlaying() && t.Mark());
    CHECK(!tick(0, {}).flags.timing.run && t.Mark());
    CHECK(timeline.Play() && tick(.25f).flags.timing.run == 2 && t.Mark()); // no valid start
    CHECK(t.Mark());
    timeline.StopPlay();
    CHECK(timeline.Play() && tick(.25f).flags.timing.run == 3 && t.Mark()); // across takes
    CHECK(t.Mark() && t.Mark() && t.Mark()); // identical sample and an incomplete pair
    auto rows = Export(t, dir);
    const auto mix = light ? 58 : 59;
    CHECK(rows[1][mix] == "0" && rows[2][mix] == "0.5" && rows[3][mix] == "1");
    CHECK(rows[2][light ? 59 : 58].empty() && rows[4][mix].empty() && rows[5][mix].empty() && rows[6][mix].empty());
    CHECK(rows[2][49] == "1" && rows[2][50] == "2000" && rows[2][51] == "1" && rows[2][52] == "1");
    CHECK(rows[2][54] == "0.5" && rows[2][55].empty() && rows[2][56] == "1" && rows[2][57] == "1");
    CHECK(rows[4][49].empty() && rows[4][52].empty() && rows[2][60].empty());
    Log(dir, {light ? "topic=Lighting pairs=1 rejected=3 incomplete=1" : "topic=Effects pairs=1 rejected=3 incomplete=1",
              "cycle_changes=2 timeline_samples=5", "play_id=3", "mode=dry_run"});
}

void Presentation(const fs::path& dir) {
    FlightTrace t;
    const FlightTrace::Clock::time_point start{};
    const Surface s{1920,1080,28,Budget{1024,4096,42},{Feed::Sent,520}};
    CHECK(!t.CaptureId() && !t.Present(1,s,start));
    CHECK(t.Start(true));
    const auto id = t.CaptureId();
    t.Record(nullptr,nullptr,{},start);
    auto ticket = t.Present(id,s,start);
    CHECK(ticket && !t.Present(id,s,start + 5ms));
    CHECK(t.Mark(FlightTrace::Event::Toggle,start + 9ms));
    t.Record(nullptr,nullptr,{},start + 20ms);
    CHECK(!t.Present(id,s,start + 21ms));
    t.Complete(ticket,Probe::Ready,{1,0,0,.2126f,0,0},15.);
    t.Complete(ticket,Probe::Failed);
    t.Record(nullptr,nullptr,{},start + 100ms);
    auto pending = t.Present(id,{1280,720,28,{}, {Feed::Paused,520}},start + 102ms);
    CHECK(pending);
    t.Stop();
    t.Complete(pending,Probe::Ready);
    const auto v = t.GetSnapshot();
    CHECK(v.summary.presents == 4 && v.summary.repeats == 1 && v.summary.measured == 1 &&
        v.summary.slow == 1 && v.summary.feedChanges == 1 && v.summary.budgetSamples == 2);
    auto rows = Export(t, dir);
    CHECK(rows[1][60] == "1" && rows[1][62].empty() && rows[1][66] == "1024" && rows[1][68] == "42");
    CHECK(rows[1][69] == "sent" && rows[1][70] == "520" && rows[1][71] == "ready" && rows[1][72] == "1");
    CHECK(rows[2][60] == "3" && rows[2][62] == "16.0000" && rows[2][71] == "interval");
    CHECK(rows[3][66].empty() && rows[3][71] == "pending" && rows[3][72].empty());
    CHECK(t.Start());
    t.Record(nullptr,nullptr,{},start);
    CHECK(!t.Present(id,s,start) && !t.Present(t.CaptureId(),s,start));
    t.Complete(ticket,Probe::Ready);
    CHECK(t.GetSnapshot().last.render.probe == Probe::Off && t.GetSnapshot().summary.measured == 0);
    t.Stop();
    Log(dir, {"trace.surface id=1", "paired=3 repeats=1", "requested=2 measured=1 failed=0 unsupported=0 pending=1",
              "last_feed=paused feed_changes=1", "enabled=0 requested=0",
              "trace.window source=export mark=1 event=missing age_ms=9.00 samples=3 paired=3 measured=1"});
}

void Center(const fs::path& dir) {
    using Overlay::CenterProbe;
    std::array<uint32_t,64*64> data{};
    data.fill(255);
    auto red = CenterProbe::Measure(data.data(), DXGI_FORMAT_R8G8B8A8_UNORM);
    CHECK(red.red == 1 && red.blue == 0 && red.edges == 0 && std::abs(red.luma-.2126f) < .00001f);
    auto blue = CenterProbe::Measure(data.data(), DXGI_FORMAT_B8G8R8A8_UNORM);
    CHECK(blue.blue == 1 && blue.red == 0 && blue.edges == 0);
    for (size_t i=0; i<data.size(); ++i) data[i] = ((i + i/64) & 1) ? 0x3fffffff : 0;
    const auto grid = CenterProbe::Measure(data.data(),DXGI_FORMAT_R10G10B10A2_UNORM);
    CHECK(grid.luma == .5f && grid.contrast == .5f && grid.edges == 1);
    FlightTrace t;
    CHECK(t.Start(true));
    t.Record(nullptr,nullptr,{});
    CenterProbe probe;
    auto ticket = t.Present(t.CaptureId(),{1920,1080,10});
    CHECK(ticket);
    D3D12_RESOURCE_DESC d{};
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    probe.Enqueue(t,ticket,nullptr,nullptr,nullptr,d);
    CHECK(t.GetSnapshot().last.render.probe == Probe::Unsupported);
    t.Stop();
    Log(dir, {"trace.center id=1 enabled=1 requested=1 measured=0 failed=0 unsupported=1 pending=0"});
}
}

// A synthetic texture on Microsoft's software renderer. No window, swap chain, hooks or game.
void WarpProbe(const std::filesystem::path& dir) {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<ID3D12Device> device;
    CHECK(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))));
    CHECK(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter))));
    CHECK(SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))));
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    D3D12_COMMAND_QUEUE_DESC q{};
    CHECK(SUCCEEDED(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue))));
    CHECK(SUCCEEDED(device->CreateCommandAllocator(q.Type, IID_PPV_ARGS(&allocator))));
    CHECK(SUCCEEDED(device->CreateCommandList(0, q.Type, allocator.Get(), nullptr, IID_PPV_ARGS(&list))));
    CHECK(SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))));
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = d.Height = 128;
    d.DepthOrArraySize = d.MipLevels = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ComPtr<ID3D12Resource> target;
    CHECK(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,
        D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&target))));
    D3D12_DESCRIPTOR_HEAP_DESC desc{};
    desc.NumDescriptors = 1;
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    ComPtr<ID3D12DescriptorHeap> rtv;
    CHECK(SUCCEEDED(device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&rtv))));
    auto handle = rtv->GetCPUDescriptorHandleForHeapStart();
    device->CreateRenderTargetView(target.Get(),nullptr,handle);
    const float black[4]{}, red[4]{1,0,0,1};
    D3D12_RECT center{32,32,96,96};
    list->ClearRenderTargetView(handle,black,0,nullptr);
    list->ClearRenderTargetView(handle,red,1,&center);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {target.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PRESENT};
    list->ResourceBarrier(1,&barrier);
    FlightTrace t;
    Overlay::CenterProbe probe;
    CHECK(t.Start(true));
    t.Record(nullptr,nullptr,{});
    const auto ticket = t.Present(t.CaptureId(),{128,128,unsigned(d.Format)});
    CHECK(ticket);
    probe.Enqueue(t,ticket,device.Get(),list.Get(),target.Get(),d);
    CHECK(SUCCEEDED(list->Close()));
    ID3D12CommandList* commands[]{list.Get()};
    queue->ExecuteCommandLists(1,commands);
    CHECK(SUCCEEDED(queue->Signal(fence.Get(),1)));
    HANDLE ready = CreateEventW(nullptr,FALSE,FALSE,nullptr);
    CHECK(ready && SUCCEEDED(fence->SetEventOnCompletion(1,ready)));
    const auto waited = WaitForSingleObject(ready,5000);
    CloseHandle(ready);
    CHECK(waited == WAIT_OBJECT_0 && fence->GetCompletedValue() == 1);
    probe.Resolve(t);
    const auto r = t.GetSnapshot().last.render;
    CHECK(r.probe == Probe::Ready && r.stats.red == 1 && r.stats.blue == 0 && r.stats.edges == 0);
    t.Stop();
    Log(dir, {"trace.center id=1 enabled=1 requested=1 measured=1 failed=0 unsupported=0 pending=0"});
}
void SceneTest(std::string_view test, const std::filesystem::path& dir) {
    if (test == "scene-world") World(dir);
    else if (test == "scene-lighting") Cues(dir,true);
    else if (test == "scene-effects") Cues(dir,false);
    else if (test == "scene-present") Presentation(dir);
    else if (test == "scene-center") Center(dir);
    else if (test == "scene-warp") WarpProbe(dir);
    else CHECK(false);
}
