#include "hook/scenery_draw.h"
#include "core/features/scenery_gate.h"
#include <MinHook.h>
#include <d3dcompiler.h>
#include <iostream>
#include <stdexcept>
using namespace SceneryGate;
namespace fs = std::filesystem;
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

void Camera() {
    const auto dir = fs::current_path() / "dynamic-fixture";
    fs::create_directories(dir);
    auto checkTerrain=[&](const char* body){
        std::ofstream(dir/"terrain.txt") << body;
        return gate.terrain.Load(dir/"terrain.txt");
    };
    CHECK(!checkTerrain("FCTERRAIN1 60 44 52 34875 6092 28 16599 3046 28"));
    CHECK(!checkTerrain("FCTERRAIN1 60 44 52 34875 6092 28 16599 3046 28 16599 1529 28"));
    CHECK(!checkTerrain("FCTERRAIN1 60 44 52 34875 6092 28 16599 3046 28 7461 1529 28 x"));
    CHECK(!checkTerrain("FCTERRAIN1 60 44 52 34875 6092 28 16599 3046 28 7461 1529 29"));
    CHECK(!gate.terrain.tile.area);
    CHECK(checkTerrain("FCTERRAIN1 60 44 52 34875 6092 28 16599 3046 28 7461 1529 28"));
    Flight::Observation field;
    field.mapStatus=Flight::MapStatus::Estimated;
    field.playerBlock=Flight::Block{60,47,51,0};
    field.player=field.camera=float3{};
    gate.terrain.Sample(field,500);
    CHECK(!gate.terrain.stamp);
    field.cameraTile=gate.terrain.tile;
    gate.terrain.Sample(field,501);
    CHECK(gate.terrain.stamp==501);
    field.readFailed=true;
    gate.terrain.Sample(field,502);
    CHECK(!gate.terrain.stamp && gate.terrain.samples==1);
    auto checkArch=[&](const char* body){
        std::ofstream(dir/"architecture.txt") << body;
        return gate.architecture.Load(dir/"architecture.txt",gate.terrain.tile);
    };
    CHECK(!checkArch("FCARCH1 60 43 52 1 0 180756 1466368 1104848 36"));
    CHECK(!checkArch("FCARCH1 60 44 52 1 24 180756 1466368 1104848 36"));
    CHECK(!checkArch("FCARCH1 60 44 52 2 0 180756 1466368 1104848 36 1 180756 1466368 1104848 36"));
    CHECK(!checkArch("FCARCH1 60 44 52 1 0 180756 1466368 1104848 36 junk"));
    CHECK(!gate.architecture.Possible(180756));
    CHECK(checkArch("FCARCH1 60 44 52 1 2 180756 1466368 1104848 36"));
    CHECK(gate.architecture.Possible(180756));
    gate.architecture.Observe({180756,1466368,1104848,36},3,true,false);
    CHECK(gate.architecture.batched==1 && gate.architecture.counts[2]==1);
    std::ofstream(dir / "scenery.txt") << "FCVIS1 15 0 0 0 175 2\nm1_1 1\n-1 -1 5 1 1 10\nm2_2 1\n-1 -1 -10 1 1 -5\n";
    auto write = [&](const char* body) {
        std::ofstream(dir / "dynamic.txt") << "FCGATE1 175 2 40 48 520 5\nm1_1 180756 30690 36\n" << body;
        return gate.profile.Load(dir);
    };
    CHECK(!write("m1_1 12000 5000 36"));
    CHECK(!write("m2_2 180756 5000 36"));
    CHECK(!write("m2_2 12000 5000 36 extra"));
    CHECK(!write("m2_2 12000 5000 0"));
    CHECK(write("m2_2 12000 5000 36"));
    gate.configured = gate.ready = true;
    Flight::Observation s;
    s.mapStatus = Flight::MapStatus::Haligtree;
    s.playerBlock = Flight::Block{15,0,0,0};
    s.player = float3{40,48,520};
    s.origin = s.camera = float3{};
    s.forward = float3{0,0,1};
    s.up = float3{0,1,0};
    s.aspect = 1.7778f;
    s.fovRadians = .84f;
    s.nearPlane = .05f;
    s.farPlane = 10000.f;
    gate.Sample(s, 1000);
    CHECK(!gate.Suppress(1,1000) && gate.Suppress(2,1000));
    s.forward = float3{0,0,-1};
    gate.Sample(s, 1100);
    CHECK(gate.Read(1100).visible == 3);
    gate.Sample(s, 1301);
    CHECK(gate.Read(1301).visible == 2 && gate.Suppress(1,1301));
    CHECK(!gate.Suppress(1,1552) && gate.expired == 1);
    gate.mode = Mode::Hide;
    gate.Sample(s, 1700);
    CHECK(gate.Suppress(2,1700));
    gate.mode = Mode::Pass;
    CHECK(!gate.Suppress(1,1700));
    gate.mode = Mode::Follow;
    s.camera = float3{0,0,100};
    gate.range = 25;
    gate.Sample(s, 1750);
    CHECK(gate.Read(1750).visible == 0);
    gate.range = 350;
    gate.Sample(s, 1800);
    CHECK(gate.Read(1800).visible == 3);
    s.player->x += 10;
    gate.Sample(s, 1820);
    CHECK(gate.Read(1820).reason == Reason::Area && !gate.Suppress(1,1820));
    s.player->x -= 10;
    s.playerBlock->area = 60;
    gate.Sample(s, 1840);
    CHECK(!gate.Read(1840).Valid());
    s.playerBlock->area = 15;
    s.readFailed = true;
    gate.Sample(s, 1850);
    CHECK(!gate.Read(1850).Valid());
    s.readFailed = false;
    gate.Sample(s, 1860);
    gate.StopCamera();
    CHECK(!gate.Suppress(1,1870) && gate.Read(1870).reason == Reason::Idle);
    CHECK(Flight::DungeonFrame({12,4,0,0}));
    CHECK(!Flight::DungeonFrame({60,36,32,0}) && !Flight::DungeonFrame({15,0,0,1}));
    std::ofstream(dir / "scenery.txt") << "FCVIS1 12 4 0 0 175 2\nm1_1 1\n-1 -1 5 1 1 10\nm2_2 1\n-1 -1 -10 1 1 -5\n";
    CHECK(write("m2_2 12000 5000 36"));
    gate.Sample(s, 1900);
    CHECK(!gate.Read(1900).Valid());
    s.playerBlock = Flight::Block{12,4,0,0};
    s.mapStatus = Flight::MapStatus::Dungeon;
    gate.Sample(s, 1950);
    CHECK(gate.Read(1950).Valid());
    gate.Report("fixture");
    Logger::Drain();
    auto lines = Logger::GetLogLines();
    CHECK(std::any_of(lines.begin(), lines.end(), [](const auto& line) {
        return line.find("dynamic.stats source=fixture") != std::string::npos && line.find("hidden=3") != std::string::npos;
    }));
}

void AutoCamera() {
    const auto dir = fs::current_path() / "coverage-fixture";
    fs::create_directories(dir);
    const auto file = dir / "coverage.txt";
    auto write=[&](const std::string& data) {
        std::ofstream(file)<<data;
        return gate.coverage.Load(file);
    };
    const std::string m="15 0 0 0 100 8 1 1\n1 -3 -3 50 3 3 60\n180756 1466368 1104848 36 0\n";
    CHECK(!write("FCCOVER1 2\n"+m+m));
    CHECK(!write("FCCOVER1 1\n"+m+"junk"));
    CHECK(!write("FCCOVER1 1\n15 0 0 0 1 0 1 1\n1 2 0 0 1 1 1\n9000 24000 4000 12 0"));
    CHECK(!gate.coverage.Enabled());
    CHECK(write("FCCOVER1 2\n"+m+"16 0 0 0 0 4 0 0\n"));
    Flight::Observation a;
    a.playerBlock=Flight::Block{15,0,0,0};
    a.player=float3{100,0,0}; a.origin=a.camera=float3{};
    a.forward=float3{0,0,1}; a.up=float3{0,1,0};
    a.aspect=1.77f; a.fovRadians=.84f; a.nearPlane=.05f; a.farPlane=5000.f;
    gate.range=100; gate.Sample(a,3000);
    auto& db=gate.coverage;
    auto* area=db.Active(db.token.load());
    CHECK(area && db.wanted==1 && Coverage::Find(*area,{180756,1466368,1104848,36}));
    CHECK(!Coverage::Find(*area,{180756,1466368,1104848,32}));
    const auto runs=db.scans.load();
    for (unsigned i=1;i<=90;++i) gate.Sample(a,3000+i);
    CHECK(db.reused==90 && db.scans==runs);
    a.camera->z=-100;
    gate.Sample(a,3100);
    CHECK(db.wanted==1);
    gate.Sample(a,3220);
    gate.Sample(a,3389);
    CHECK(db.wanted==1);
    gate.Sample(a,3390);
    CHECK(db.wanted==0 && db.Denied(*area,0,db.token.load()));
    a.player->x=0; a.player->z=55;
    gate.Sample(a,3395);
    CHECK(db.wanted==1);
    a.playerBlock->area=16; gate.Sample(a,3410);
    CHECK(db.Active(db.token.load())->parts.empty() && db.wanted==0);
    a.playerBlock->area=17; gate.Sample(a,3430);
    CHECK(!db.token && !gate.Read(3430).Valid());
    a.playerBlock->area=15; a.readFailed=true; gate.Sample(a,3450);
    CHECK(!db.token);
    a.readFailed=false;
    a.player=float3{100,0,0};
    a.camera->z=0;
    gate.Sample(a,3600);
    CHECK(db.wanted==1);
    a.camera->z=-100;
    gate.Sample(a,3851);
    CHECK(db.wanted==0);
    SceneryBudget::Controller c;
    CHECK(c.Range(400,0)==400);
    c.Configure(true);
    CHECK(c.Read(1)==SceneryBudget::Unknown);
    uint64_t ms=10;
    auto frames=[&](unsigned n, unsigned dt, unsigned pct) {
        for(unsigned i=0;i<n;++i) c.Observe(ms+=dt,Flight::Budget{pct,100});
    };
    frames(26,20,60);
    CHECK(c.Range(400,ms)==400);
    frames(25,20,95);
    CHECK(c.Read(ms)==SceneryBudget::Critical && c.Range(400,ms)==200);
    frames(150,20,70);
    CHECK(c.Read(ms)==SceneryBudget::Reduced && c.Range(400,ms)==300);
    frames(150,20,60);
    CHECK(c.Read(ms)==SceneryBudget::Normal);
    frames(20,50,45);
    CHECK(c.Read(ms)==SceneryBudget::Reduced && c.Range(25,ms)==25);
    CHECK(c.Read(ms+1600)==SceneryBudget::Unknown);
    c.Observe(ms+=500,std::nullopt);
    CHECK(c.Read(ms)==SceneryBudget::Unknown);
    c.Configure(true);
    frames(26,20,60);
    for (int i=0;i<6;++i) {
        frames(12,17,18);
        frames(1,307,18);
        if (i==0) CHECK(c.Read(ms)==SceneryBudget::Normal);
        if (i==1) CHECK(c.Read(ms)==SceneryBudget::Reduced);
    }
    CHECK(c.Read(ms)==SceneryBudget::Critical);
    frames(150,20,18);
    CHECK(c.Read(ms)==SceneryBudget::Reduced);
    frames(1,1600,18);
    CHECK(c.Read(ms)==SceneryBudget::Unknown && !c.slowMs);
    c.Configure(false);
    CHECK(!c.BlockStream());
    gate.Report("auto-fixture");
    Logger::Drain();
    auto log=Logger::GetLogLines();
    for(auto marker:{"scenery.budget source=present","slow_ms=307","coverage.work source=auto-fixture"})
        CHECK(std::any_of(log.begin(),log.end(),[&](auto& line){return line.find(marker)!=std::string::npos;}));
    CHECK(std::any_of(log.begin(),log.end(),[](auto& line){return line.find("coverage.state source=auto-fixture")!=std::string::npos;}));
}

// Optional local integration case. Verify a generated catalogue through the
// production reader without shipping game data or needing a graphics device.
void CheckCatalogue(const fs::path& dir) {
    TerrainProbe tile;
    ArchitectureProbe probe;
    CHECK(tile.Load(dir/"terrain.txt"));
    CHECK(probe.Load(dir/"architecture.txt",tile.tile));
    std::array<unsigned,ArchitectureProbe::Families*ArchitectureProbe::Levels> expected{};
    for(unsigned i=0;i<probe.size;++i) {
        const auto& row=probe.rows[i];
        CHECK(probe.Possible(row.key.indices));
        ++expected[row.slot];
        // A known index count with a different buffer length must still pass
        // through uncounted. No valid vertex view can have an odd byte size.
        auto wrong=row.key;
        wrong.vb^=1;
        probe.Observe(wrong,1,true,false);
    }
    CHECK(probe.rejected==probe.size);
    constexpr unsigned repeats=4096;
    const auto start=Clock::now();
    for(unsigned r=0;r<repeats;r++) for(unsigned i=0;i<probe.size;++i) {
        const auto& row=probe.rows[i];
        probe.Observe(row.key,1,true,false);
    }
    const auto ns=std::chrono::duration<double,std::nano>(Clock::now()-start).count();
    for(unsigned i=0;i<expected.size();++i)
        CHECK(probe.counts[i]==uint64_t(repeats)*expected[i]);
    CHECK(!probe.expired && !probe.batched && probe.rejected==probe.size);
    std::cout << "architecture.fixture rows=" << probe.size << " matches=" << probe.size*repeats
              << " bad_lengths=" << probe.rejected << " matcher_mean_ns=" << ns/(probe.size*repeats) << '\n';
}

void Render();
int main(int argc, char** argv) try {
    CHECK(argc >= 2);
    if (std::string_view(argv[1]) == "camera") { Camera(); AutoCamera(); }
    else if (std::string_view(argv[1]) == "architecture") {
        CHECK(argc==3);
        CheckCatalogue(argv[2]);
    }
    else Render();
    std::cout << "dynamic." << argv[1] << " ok\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Failure: " << e.what() << '\n';
    return 1;
}

// A real WARP command list and pipeline-statistics query. Only synthetic vertices.
void Render() {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<ID3D12Device> device;
    CHECK(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))));
    CHECK(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter))));
    CHECK(SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))));
    ComPtr<ID3D12CommandQueue> queue;
    D3D12_COMMAND_QUEUE_DESC q{};
    CHECK(SUCCEEDED(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue))));
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    CHECK(SUCCEEDED(device->CreateCommandAllocator(q.Type, IID_PPV_ARGS(&allocator))));
    CHECK(SUCCEEDED(device->CreateCommandList(0, q.Type, allocator.Get(), nullptr, IID_PPV_ARGS(&list))));
    CHECK(SUCCEEDED(list->Close()));
    D3D12_ROOT_SIGNATURE_DESC root{};
    root.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ComPtr<ID3DBlob> blob, vs;
    CHECK(SUCCEEDED(D3D12SerializeRootSignature(&root, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr)));
    ComPtr<ID3D12RootSignature> sig;
    CHECK(SUCCEEDED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&sig))));
    const char shader[] = "float4 main(float3 p:POSITION):SV_Position {return float4(p,1);}";
    CHECK(SUCCEEDED(D3DCompile(shader, sizeof shader, nullptr, nullptr, nullptr, "main", "vs_5_0", 0, 0, &vs, nullptr)));
    D3D12_INPUT_ELEMENT_DESC element{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = sig.Get();
    pso.VS = {vs->GetBufferPointer(),vs->GetBufferSize()};
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.InputLayout = {&element,1};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.SampleDesc.Count = 1;
    pso.SampleMask = UINT_MAX;
    ComPtr<ID3D12PipelineState> pipeline;
    CHECK(SUCCEEDED(device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&pipeline))));
    auto buffer = [&](UINT bytes, bool readback = false) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = readback ? D3D12_HEAP_TYPE_READBACK : D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1;
        desc.Width = bytes;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> b;
        CHECK(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            readback ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr, IID_PPV_ARGS(&b))));
        return b;
    };
    constexpr Shape tag{180756,30690,36};
    constexpr unsigned size = tag.indices * 2;
    constexpr unsigned tail = 1104848, start = 361520, total = 1466368;
    static_assert(Shape::Align16(size) == start && Shape::Align16(tag.vertices * tag.stride) == tail);
    CHECK(tag.Packed(total,2,tail,36,start));
    CHECK(!tag.Packed(total,4,tail,36,start) && !tag.Packed(total,2,tail,40,start));
    CHECK(!tag.Packed(total,2,tail-8,36,start) && !tag.Packed(total+16,2,tail,36,start));
    CHECK(!tag.Packed(total,2,tail,36,start+16) && !tag.Packed(total,2,tail,36,0));
    auto vb = buffer(tag.vertices * tag.stride + 36);
    auto ib = buffer(total + 16);
    void* data{};
    CHECK(SUCCEEDED(ib->Map(0,nullptr,&data)));
    for (unsigned i = 0; i < tag.indices; ++i) static_cast<uint16_t*>(data)[i] = uint16_t(i%3);
    ib->Unmap(0,nullptr);
    using Stats = D3D12_QUERY_DATA_PIPELINE_STATISTICS;
    constexpr UINT n = 16;
    auto results = buffer(sizeof(Stats)*n,true);
    D3D12_QUERY_HEAP_DESC desc{D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS, n};
    ComPtr<ID3D12QueryHeap> query;
    CHECK(SUCCEEDED(device->CreateQueryHeap(&desc,IID_PPV_ARGS(&query))));
    gate.configured = true;
    gate.terrain.tile={60,44,52,0};
    gate.terrain.layouts[0]=tag;
    gate.architecture.rows[0]={{tag.indices,total,tail,tag.stride},0};
    gate.architecture.possible[tag.indices%ArchitectureProbe::Buckets]=true;
    gate.architecture.size=1;
    gate.profile.parts[0] = tag;
    gate.profile.count = 1;
    CHECK(MH_Initialize() == MH_OK);
    CHECK(Attach(device.Get()));
    CHECK(SUCCEEDED(list->Reset(allocator.Get(),pipeline.Get())));
    list->SetGraphicsRootSignature(sig.Get());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const D3D12_INDEX_BUFFER_VIEW iv{ib->GetGPUVirtualAddress(),size,DXGI_FORMAT_R16_UINT};
    const auto type = D3D12_QUERY_TYPE_PIPELINE_STATISTICS;
    for (unsigned i = 0; i < n; ++i) {
        D3D12_VERTEX_BUFFER_VIEW vv{vb->GetGPUVirtualAddress(),tag.vertices * tag.stride,tag.stride};
        if (i == 2) vv.SizeInBytes += 36;
        auto view = iv;
        if (i >= 6) {
            view.SizeInBytes = total;
            vv = {ib->GetGPUVirtualAddress() + start,tail,tag.stride};
            if (i == 8 || i == 13) vv.BufferLocation += 16;
            if (i == 9) view.SizeInBytes -= 16;
        }
        list->IASetVertexBuffers(0,1,&vv);
        list->IASetIndexBuffer(&view);
        list->BeginQuery(query.Get(), type, i);
        gate.mode = Mode::Follow;
        gate.Publish(Now(), Reason::Camera, (i == 0 || i == 6) ? 1 : 0);
        if (i == 3) gate.StopCamera();
        if (i == 4) gate.mode = Mode::Pass;
        if (i == 5) gate.mode = Mode::Hide;
        if (i == 10) gate.StopCamera();
        if (i>=11) {
            if (i==11) {
                std::istringstream input("FCCOVER1 1\n15 0 0 0 1 0 1 1\n1 0 0 200 1 1 201\n180756 1466368 1104848 36 0\n");
                CHECK(gate.coverage.Parse(input));
            }
            Flight::Observation a;
            a.playerBlock=Flight::Block{15,0,0,0};
            a.player=float3{100,0,0}; a.origin=a.camera=float3{};
            a.forward=float3{0,0,1}; a.up=float3{0,1,0};
            a.aspect=1.77f; a.fovRadians=.84f; a.nearPlane=.05f; a.farPlane=5000.f;
            gate.range=i==11?350:100;
            gate.Sample(a,Now());
            if(i==14) gate.mode=Mode::Pass;
            if(i==15) gate.StopCamera();
        }
        // Use the same packed buffer for one match, two invalid offsets
        // and a stale camera. Statistics must not change any GPU query.
        if (i>=6 && i<=9) gate.terrain.stamp=Now()-(i==7?500:0);
        list->DrawIndexedInstanced(tag.indices,1,0,0,0);
        list->EndQuery(query.Get(), type, i);
    }
    list->ResolveQueryData(query.Get(),type,0,n,results.Get(),0);
    CHECK(SUCCEEDED(list->Close()));
    ID3D12CommandList* ptr = list.Get();
    queue->ExecuteCommandLists(1,&ptr);
    ComPtr<ID3D12Fence> fence;
    CHECK(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))));
    CHECK(SUCCEEDED(queue->Signal(fence.Get(),1)));
    CHECK(SUCCEEDED(fence->SetEventOnCompletion(1,nullptr)));
    CHECK(SUCCEEDED(results->Map(0,nullptr,&data)));
    bool ok = true;
    for (unsigned i = 0; i < n; ++i) {
        auto primitives = static_cast<Stats*>(data)[i].IAPrimitives;
        std::cout << "case=" << i << " primitives=" << primitives << '\n';
        ok &= primitives == ((i == 1 || i == 5 || i == 7 || i == 12) ? 0u : tag.indices/3);
    }
    results->Unmap(0,nullptr);
    Detach();
    CHECK(MH_Uninitialize() == MH_OK);
    CHECK(gate.terrain.matches[0]==1 && gate.terrain.rejected==2 && gate.terrain.expired==1);
    CHECK(gate.architecture.counts[0]==1 && gate.architecture.rejected==2 && gate.architecture.expired==1);
    CHECK(!gate.terrain.stamp);
    CHECK(ok && gate.checked == n-2 && gate.rejected == 3 && gate.rejectedFlags == 96);
    CHECK(gate.hidden == 4 && gate.matched == 11 && gate.packed == 6 && gate.separate == 5);
    Logger::Drain();
    auto lines = Logger::GetLogLines();
    CHECK(std::any_of(lines.begin(), lines.end(), [](const auto& line) {
        return line.find("architecture.draw source=detach")!=std::string::npos &&
            line.find("a=1/0/0")!=std::string::npos;
    }));
    CHECK(std::any_of(lines.begin(), lines.end(), [](const auto& line) {
        return line.find("terrain.draw source=detach")!=std::string::npos &&
            line.find("small=1 medium=0 large=0 rejected=2 expired=1")!=std::string::npos;
    }));
    CHECK(std::any_of(lines.begin(), lines.end(), [](const auto& line) {
        return line.find("dynamic.layout source=detach packed16=6 separate=5 width=2 offset_bytes=361520") != std::string::npos;
    }));
}
