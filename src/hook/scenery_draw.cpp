#ifdef FREECAM_DYNAMIC
#include "hook/scenery_draw.h"
#include "core/features/scenery_gate.h"
#include "hook/grid_stream.h"
#include <MinHook.h>

namespace SceneryGate {
namespace {
using List = ID3D12GraphicsCommandList;
using Index = D3D12_INDEX_BUFFER_VIEW;
using Vertex = D3D12_VERTEX_BUFFER_VIEW;
using Id = UINT;
using ResetFn = HRESULT (STDMETHODCALLTYPE*)(List*, ID3D12CommandAllocator*, ID3D12PipelineState*);
using StateFn = void (STDMETHODCALLTYPE*)(List*, ID3D12PipelineState*);
using BundleFn = void (STDMETHODCALLTYPE*)(List*, List*);
using IndexFn = void (STDMETHODCALLTYPE*)(List*, const Index*);
using VertexFn = void (STDMETHODCALLTYPE*)(List*, Id, Id, const Vertex*);
using DrawFn = void (STDMETHODCALLTYPE*)(List*, Id, Id, Id, INT, Id);
ResetFn reset{};
StateFn clear{};
BundleFn bundle{};
IndexFn index{};
VertexFn vertex{};
DrawFn draw{};

// One writer per D3D12 command list while recording. A slot never changes
// owners while installed. An untracked list always draws normally.
struct Bindings {
    std::atomic<List*> owner{};
    Id ib{}, width{}, vb{}, stride{};
    D3D12_GPU_VIRTUAL_ADDRESS ibStart{}, vbStart{};
    void Clear() { ib = width = vb = stride = 0; ibStart = vbStart = 0; }
};
constexpr size_t Capacity = 4096;
Bindings table[Capacity];
Bindings* Lookup(List* list, bool create = false) {
    const size_t key = (uintptr_t(list) >> 4) * 11400714819323198485ull >> 52;
    for (unsigned i = 0; i != 4; ++i) {
        auto& b = table[(key + i) % Capacity];
        auto* p = b.owner.load(std::memory_order_relaxed);
        if (p == list) return &b;
        if (!p) {
            if (!create) return nullptr;
            if (b.owner.compare_exchange_strong(p, list)) return &b;
        }
    }
    if (create) ++gate.collisions;
    return nullptr;
}

HRESULT STDMETHODCALLTYPE Reset(List* list, ID3D12CommandAllocator* a, ID3D12PipelineState* p) {
    auto hr = reset(list, a, p);
    if (SUCCEEDED(hr) && gate.ready.load(std::memory_order_relaxed)) {
        ++gate.resets;
        if (auto* b = Lookup(list, true)) b->Clear();
    }
    return hr;
}
void STDMETHODCALLTYPE Clear(List* list, ID3D12PipelineState* p) {
    if (auto* b = Lookup(list)) b->Clear();
    clear(list, p);
}
void STDMETHODCALLTYPE Bundle(List* list, List* commands) {
    if (auto* b = Lookup(list)) b->Clear();
    bundle(list, commands);
}
void STDMETHODCALLTYPE BindIndex(List* list, const Index* v) {
    if (auto* b = Lookup(list)) {
        b->ibStart = v ? v->BufferLocation : 0;
        b->ib = b->ibStart ? v->SizeInBytes : 0;
        b->width = !v ? 0 : v->Format == DXGI_FORMAT_R16_UINT ? 2 : v->Format == DXGI_FORMAT_R32_UINT ? 4 : 0;
    }
    index(list, v);
}
void STDMETHODCALLTYPE BindVertex(List* list, Id first, Id n, const Vertex* v) {
    if (!first && n) if (auto* b = Lookup(list)) {
        b->vbStart = v ? v->BufferLocation : 0;
        b->vb = b->vbStart ? v->SizeInBytes : 0;
        b->stride = v ? v->StrideInBytes : 0;
    }
    vertex(list, first, n, v);
}
bool Filter(List* list, Id count, Id instances, Id start, INT base, Id instance) {
    if (count < 240 || !gate.ready.load(std::memory_order_acquire)) return false;
    auto& p=gate.terrain;
    if (const auto stamp=p.stamp.load(std::memory_order_relaxed)) {
        if (gate.architecture.Possible(count)) {
            const auto* b=Lookup(list);
            const bool valid=b && !start && !base && !instance && b->width==2 &&
                b->ibStart && b->vbStart>b->ibStart && b->ib>b->vb &&
                b->vbStart-b->ibStart==b->ib-b->vb;
            gate.architecture.Observe(valid?Coverage::Key{count,b->ib,b->vb,b->stride}:Coverage::Key{},
                                      instances,valid,Now()-stamp>Expiry);
        }
        if (count<3000) return false;
        for (unsigned i=0;i<p.layouts.size();++i) {
            const auto& shape=p.layouts[i];
            if (count!=shape.indices) continue;
            const auto* b=Lookup(list);
            if (Now()-stamp>Expiry) ++p.expired;
            else if (!b || !b->ibStart || b->vbStart<=b->ibStart || instances!=1 || start || base || instance ||
                     !shape.Packed(b->ib,b->width,b->vb,b->stride,b->vbStart-b->ibStart)) ++p.rejected;
            else ++p.matches[i];
            break;
        }
    }
    if (count < 9000) return false;
    if (gate.coverage.Enabled()) {
        auto& db=gate.coverage;
        const auto stamp=db.token.load(std::memory_order_acquire);
        const auto* area=db.Active(stamp);
        if (!area || instances!=1 || start || base || instance) return false;
        auto* b=Lookup(list);
        if (!b || b->width!=2 || !b->ibStart || !b->vbStart || b->vbStart<=b->ibStart ||
            b->vb>=b->ib || b->vbStart-b->ibStart!=b->ib-b->vb) return false;
        const auto* d=Coverage::Find(*area,{count,b->ib,b->vb,b->stride});
        if (!d) return false;
        ++gate.checked;
        gate.lastWidth=2; gate.lastSeparation=b->ib-b->vb;
        gate.lastIndexBytes=b->ib; gate.lastVertexBytes=b->vb; gate.lastStride=b->stride;
        ++gate.packed; ++gate.matched;
        auto& c=area->counters[d->part];
        ++c.submitted;
        if (gate.mode.load()!=Mode::Follow || !db.Denied(*area,d->part,stamp)) return false;
        if (Now()-(stamp>>16)>Expiry) { ++gate.expired; return false; }
        ++gate.hidden; ++c.filtered;
        return true;
    }
    const auto& profile = gate.profile;
    for (unsigned i = 0; i < profile.count; ++i) {
        auto& part = profile.parts[i];
        if (part.indices != count) continue;
        ++gate.checked;
        auto* b = Lookup(list);
        gate.lastIndexBytes = b ? b->ib : 0;
        gate.lastVertexBytes = b ? b->vb : 0;
        gate.lastStride = b ? b->stride : 0;
        // Keep only a relative offset inside the bound view for diagnostics.
        const auto delta = b && b->vbStart > b->ibStart && b->vbStart - b->ibStart < b->ib
            ? unsigned(b->vbStart - b->ibStart) : 0u;
        gate.lastWidth = b ? b->width : 0;
        gate.lastSeparation = delta;
        const bool shared = b && part.Packed(b->ib, b->width, b->vb, b->stride, delta);
        const unsigned flags = (!b ? 1u : 0u) | (instances != 1 ? 2u : 0u) | (start ? 4u : 0u) |
            (base ? 8u : 0u) | (instance ? 16u : 0u) | (b && !shared && !part.Index(b->ib, b->width) ? 32u : 0u) |
            (b && !shared && !part.Vertex(b->vb, b->stride) ? 64u : 0u);
        if (flags) {
            gate.rejectedFlags.fetch_or(flags);
            ++gate.rejected;
            return false;
        }
        if (shared) ++gate.packed;
        else ++gate.separate;
        return gate.Suppress(1u << i, Now());
    }
    return false;
}
void STDMETHODCALLTYPE Draw(List* list, Id count, Id instances, Id start, INT base, Id instance) {
    if (!Filter(list, count, instances, start, base, instance))
        draw(list, count, instances, start, base, instance);
}

// Public ID3D12GraphicsCommandList interface slots, in Windows SDK order.
struct Callback { unsigned slot; void* callback; void** original; void* target{}; };
Callback callbacks[] = {
    {10, (void*)Reset, (void**)&reset}, {11, (void*)Clear, (void**)&clear},
    {27, (void*)Bundle, (void**)&bundle}, {43, (void*)BindIndex, (void**)&index},
    {44, (void*)BindVertex, (void**)&vertex}, {13, (void*)Draw, (void**)&draw}
};
}

bool Attach(ID3D12Device* device) {
    if (!gate.configured || (!gate.profile.count && !gate.coverage.Enabled()) || !device || gate.ready) return false;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> list;
    const auto type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(device->CreateCommandAllocator(type, IID_PPV_ARGS(&allocator))) ||
        FAILED(device->CreateCommandList(0, type, allocator.Get(), nullptr, IID_PPV_ARGS(&list))) ||
        FAILED(list->Close())) {
        LOG_WARN("dynamic.attach source=dx12 result=unavailable stage=list fallback=pass");
        return false;
    }
    auto** methods = *reinterpret_cast<void***>(list.Get());
    for (auto& cb : callbacks) {
        auto* target = methods[cb.slot];
        auto status = MH_CreateHook(target, cb.callback, cb.original);
        if (status == MH_OK) {
            cb.target = target;
            status = MH_EnableHook(target);
        }
        if (status != MH_OK) {
            LOG_WARN("dynamic.attach source=dx12 slot=%u result=unavailable status=%d fallback=pass", cb.slot, int(status));
            Detach();
            return false;
        }
    }
#ifdef FREECAM_GRID
    if (gate.coverage.Enabled()) Grid::Attach();
#endif
    gate.ready = true;
    LOG_INFO("dynamic.attach source=dx12 result=ready command_lists=%zu probes=4 expiry_ms=%llu", Capacity, Expiry);
    return true;
}

void Detach() {
    gate.ready = false;
#ifdef FREECAM_GRID
    Grid::Detach();
#endif

    gate.StopCamera();
    for (size_t i = std::size(callbacks); i; --i) {
        auto& cb = callbacks[i - 1];
        if (cb.target) {
            const auto result = MH_RemoveHook(cb.target);
            if (result != MH_OK) LOG_WARN("dynamic.detach slot=%u status=%d", cb.slot, int(result));
            cb.target = nullptr;
        }
    }
    if (gate.configured.exchange(false)) gate.Report("detach");
}

void Configure(const std::filesystem::path& dir) {
    auto start = Clock::now();
    const auto build = Flight::DetectBuild();
    std::error_code ec;
    const auto file=dir/"coverage.txt";
    const bool automatic=std::filesystem::exists(file,ec);
    gate.configured = build == Flight::Build::Ww2720 && !ec &&
        (automatic ? gate.coverage.Load(file) : gate.profile.Load(dir));
    if (automatic || ec) {
        ec.clear();
        const auto terrain=dir/"terrain.txt";
        if (gate.configured && std::filesystem::exists(terrain,ec)) {
            const bool ok=gate.terrain.Load(terrain);
            LOG_INFO("terrain.load source=profile result=%s levels=3 expiry_ms=%llu elapsed_ms=%.2f",
                ok?"ok":"ignored",Expiry,std::chrono::duration<double,std::milli>(Clock::now()-start).count());
        } else if (ec) LOG_WARN("terrain.load source=profile result=unavailable error=%d",ec.value());
        ec.clear();
        const auto topology=dir/"architecture.txt";
        if (gate.configured && std::filesystem::exists(topology,ec)) {
            const bool ok=gate.architecture.Load(topology,gate.terrain.tile);
            LOG_INFO("architecture.load source=profile result=%s layouts=%u limit=%u mode=observe elapsed_ms=%.2f",
                ok?"ok":"ignored",gate.architecture.size,ArchitectureProbe::Capacity,
                std::chrono::duration<double,std::milli>(Clock::now()-start).count());
        } else if (ec) LOG_WARN("architecture.load source=profile result=unavailable error=%d",ec.value());
        const auto& db=gate.coverage;
        LOG_INFO("coverage.load source=profile result=%s maps=%zu expanded=%u assets=%u models=%u layouts=%u boxes=%u elapsed_ms=%.2f",
            gate.configured.load()?"ok":"unavailable",db.areas.size(),db.expanded,db.assets,db.pieces,db.layouts,
            db.bounds,std::chrono::duration<double,std::milli>(Clock::now()-start).count());
        return;
    }
    LOG_INFO("dynamic.load source=profile result=%s supported=%d pieces=%u limit=%u boxes=%u group=%u elapsed_ms=%.2f",
        gate.configured.load() ? "ok" : "unavailable", build == Flight::Build::Ww2720, gate.profile.count,
        Limit, gate.profile.scene.Boxes(), gate.profile.scene.Group(), std::chrono::duration<double, std::milli>(Clock::now()-start).count());
}
}
#endif
