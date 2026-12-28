#ifdef FREECAM_GRID
#include "hook/grid_stream.h"
#include "hook/fog_control.h"
#include "core/features/grid_policy.h"
#include "core/features/resource_budget.h"
#include "utils/windows_lean.h"
#include "utils/debug.h"
#include "gui/helpers.h"
#include <MinHook.h>
#include <intrin.h>
#include <atomic>
#include <cstring>
#include <type_traits>

namespace Grid {
namespace {
struct alignas(16) Point { float x,y,z,w; };
using PrepareFn=uintptr_t(*)(void*,const Point*,uint8_t,const Requests*);
using ProjectFn=XZ*(*)(void*,XZ*,const Point*);
PrepareFn prepare{};
ProjectFn project{};
void* hooks[2]{};
uintptr_t base{};
struct Counters {
    std::atomic<uint64_t> prepare{}, project{}, selected{}, redirected{}, rejected{}, dropped{}, peakUs{};
    std::atomic<unsigned> tracked[2]{}, valid[2]{}, calls[2]{}, projections[2]{};
    std::atomic<unsigned> area{}, reason{}, protectedCount{}, targetTracked{}, failures{};
    std::atomic<uint64_t> lastReady{}, lastSample{};
    std::atomic<bool> attached{}, armed{};
    std::atomic<unsigned> epoch{};
    std::atomic<uint64_t> probes{}, hits{}, walks{}, walked{}, planErrors{}, pinErrors{}, mismatch{}, drift{};
    std::atomic<uint64_t> ticks{}, activeTicks{}, activeCalls{};
    std::atomic<int> dx{},dz{};
    std::atomic<unsigned> planStatus{};
    std::atomic<uint64_t> lastStop{}, stops{};
    std::atomic<uint64_t> budgetStops{},added{},retired{},comparisons{};
    std::atomic<bool> compact{}, holding{};
    std::atomic<uint64_t> holds{}, fallback{}, unavailable{};
    std::atomic<unsigned> small{}, medium{}, large{};
} stats;
enum Reason : unsigned { Idle, Interior, Outside, Waiting, Ready, Centered, Shifting, Invalid, Capacity };
const char* Explain(unsigned why) {
    switch(why) {
    case Interior:return "Interior map. Field streaming stays native.";
    case Outside:return "Unsupported tile or beyond 768 m.";
    case Waiting:return "Waiting for a stable field grid.";
    case Ready:return "Field grid verified. Native center.";
    case Centered:return "Camera in player tile.";
    case Shifting:return "Camera drives field selection.";
    case Invalid:return "Grid check failed. Native center.";
    case Capacity:return "Player protection failed. Native center.";
    default:return "Enable Freecam to inspect the field grid.";
    }
}
Frame snapshot{};
std::atomic_flag busy{};
struct Ticket {
    uintptr_t grid{};
    unsigned epoch{};
    Frame frame{};
    Requests pins{};
    bool changed{}, hold{};
};
struct Session {
    Ticket ticket{};
    Guard guard{};
    uint64_t nextProbe{};
    Id previousTarget{};
    Id compactTarget{};
    bool holding{}, lost{};
    unsigned epoch{};
    Id inventory[128]{};
    size_t count{};
    void Compare(const Id* tiles, size_t n) {
        // Both inventories are bounded by Inventory. Only compare successful
        // samples in the same epoch. A tracked ID is not a GPU residency claim.
        if (count) {
            unsigned kept=0;
            for (size_t i=0;i<n;++i)
                kept+=std::find(inventory,inventory+count,tiles[i])!=inventory+count;
            ++stats.comparisons;
            stats.added+=n-kept;
            stats.retired+=count-kept;
        }
        std::copy_n(tiles,n,inventory);
        count=n;
        unsigned levels[3]{};
        for(size_t i=0;i<n;++i) {
            const auto level=tiles[i]&15;
            if(level<3) ++levels[level];
        }
        stats.small=levels[0]; stats.medium=levels[1]; stats.large=levels[2];
    }
};
thread_local Session local;
enum class StopCause : unsigned {
    None, Manual, Freecam, Field, Budget, Drift, Inventory, Projection, Pins, SampleGap, GridGap
};
const char* StopLabel(uint64_t packed) {
    switch (StopCause(packed & 255)) {
    case StopCause::Manual: return "menu";
    case StopCause::Freecam: return "freecam";
    case StopCause::Field: return "map or range";
    case StopCause::Budget: return "budget";
    case StopCause::Drift: return "movement";
    case StopCause::Inventory: return "inventory";
    case StopCause::Projection: return "projection";
    case StopCause::Pins: return "player tiles";
    case StopCause::SampleGap: return "camera timeout";
    case StopCause::GridGap: return "grid timeout";
    default: return "none";
    }
}
void ResetArm(unsigned why,StopCause cause,uint64_t age=0) {
    // Preserve the first failure through subsequent native probes. Never
    // restart streaming automatically after a gap or a map transition.
    if (stats.armed.exchange(false)) {
        stats.lastStop=(age<<8)|unsigned(cause);
        ++stats.stops;
    }
    stats.lastReady=0;
    stats.holding=false;
    stats.reason=why;
    ++stats.epoch;
}
template<class T>
bool Read(uintptr_t p, T& out) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (p<65536 || p>UINTPTR_MAX-sizeof(T)) return false;
    // These are current-process POD snapshots on the owning engine thread.
    // Avoid a kernel round trip for every tree node. Fail closed on bad pages.
    __try {
        std::memcpy(&out,reinterpret_cast<const void*>(p),sizeof(T));
        return true;
    } __except((GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION ||
                GetExceptionCode()==EXCEPTION_IN_PAGE_ERROR) ?
                EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}
template<size_t N>
bool Match(uintptr_t offset, const char (&pattern)[N]) {
    char actual[N-1]{};
    return Read(base+offset,actual) && !std::memcmp(actual,pattern,N-1);
}
bool Compatible() {
    // WW 2.7.2.0. Check entries, callers, position copy, list limit,
    // map node layout and selection checks before installing either tap.
    return base && Flight::DetectBuild()==Flight::Build::Ww2720 &&
        Match(0x63a940,"\x40\x56\x57\x41\x56\x48\x83\xec\x30\x48\xc7\x44\x24\x20\xfe\xff\xff\xff") &&
        Match(0x66ef9f,"\x48\x03\xb7\x80\xb7\x00\x00\x48\x8b\xce\xe8\x92\xb9\xfc\xff") &&
        Match(0x63a9d3,"\x0f\x28\x02\x41\x0f\x11\x86\xb0\x0d\x00\x00\x45\x88\x86\xaa\x0d\x00\x00") &&
        Match(0x63aa75,"\x48\xff\xc0\x48\x83\xf8\x20\x76\x18") &&
        Match(0x633000,"\x48\x83\xec\x18\xf3\x41\x0f\x10\x00\xf3\x0f\x5c\x41\x6c\xf3\x41\x0f\x10\x48\x08") &&
        Match(0x639b05,"\x4d\x8d\x86\xb0\x0d\x00\x00\x48\x8d\x54\x24\x38\x49\x8b\x8e\xd0\x0c\x00\x00\xe8\xe3\x94\xff\xff") &&
        Match(0x639bb2,"\x8b\x43\x20\x89\x45\xa8\x48\x8b\x73\x28") &&
        Match(0x639d61,"\x80\x7e\x2a\x00\x75\x18\x80\x7e\x2b\x00\x75\x12\x80\x7e\x2c\x00\x75\x0c") &&
        Match(0x63a1d0,"\x8b\x44\x24\x58\x3b\x01\x74\x0b\x48\x83\xc1\x04\x48\x3b\xca\x75\xf3");
}
// Traverse only while the native owner is preparing this grid, never on a
// background or render thread. A broken edge/count invalidates the entire plan.
struct Header {
    uintptr_t metadata;
    uint32_t area;
    uint8_t reserved[0x2c];
    uintptr_t sentinel;
    size_t count;
};
static_assert(offsetof(Header,sentinel)==0x38 && sizeof(Header)==0x48);
struct Node {
    uintptr_t left,parent,right;
    uint8_t color,nil,pad[6];
    Id id;
};
static_assert(offsetof(Node,id)==0x20);
bool Inventory(const Header& h, Id (&ids)[128]) {
    if (!h.count || h.count>128) return false;
    Node head{};
    if (!Read(h.sentinel,head) || !head.nil || head.parent==h.sentinel) return false;
    uintptr_t stack[128]{head.parent};
    size_t top=1,used=0;
    while(top) {
        Node node{};
        if (used>=h.count || !Read(stack[--top],node) || node.nil) return false;
        ids[used++]=node.id;
        for (auto child:{node.left,node.right}) {
            if (child==h.sentinel) continue;
            if (top>=128 || used+top>=h.count) return false;
            stack[top++]=child;
        }
    }
    return used==h.count;
}
uint64_t Frequency() {
    static const auto hz=[] { LARGE_INTEGER f{}; QueryPerformanceFrequency(&f); return uint64_t(f.QuadPart); }();
    return hz;
}
struct Timer {
    bool active{};
    LARGE_INTEGER start{};
    Timer(){ QueryPerformanceCounter(&start); }
    ~Timer(){
        LARGE_INTEGER end{};
        QueryPerformanceCounter(&end);
        const uint64_t elapsed=end.QuadPart-start.QuadPart;
        const uint64_t us=elapsed*1000000/Frequency();
        stats.ticks.fetch_add(elapsed,std::memory_order_relaxed);
        if (active) {
            stats.activeTicks.fetch_add(elapsed,std::memory_order_relaxed);
            ++stats.activeCalls;
        }
        if (us>stats.peakUs.load()) stats.peakUs=us;
    }
};
bool Select(uintptr_t address, const Point* pos, uint8_t valid, const Requests* incoming, Requests& out) {
    Timer measure;
    auto& t=local.ticket;
    t.grid=0;
    ++stats.prepare;
    Header h{};
    if (!Read(address+0xcd0,h)) { ++stats.failures; return false; }
    if (h.area!=60 && h.area!=61) return false;
    const auto index=h.area-60;
    ++stats.calls[index];
    stats.tracked[index]=unsigned(h.count);
    stats.valid[index]=valid;
    if (!stats.attached || !valid || !h.count || !stats.lastSample.load()) return false;
    auto epoch=stats.epoch.load();
    if (local.epoch!=epoch) { local={}; local.epoch=epoch; }
    if (busy.test_and_set()) { ++stats.dropped; return false; }
    auto f=snapshot;
    busy.clear();
    auto now=GetTickCount64();
    if ((f.player>>24)!=h.area || !Eligible(f,now)) return false;
    ++stats.selected;
    t={address,epoch,f};
    auto& guard=local.guard;
    const bool armed=stats.armed;
    if (armed && SceneryBudget::control.BlockStream()) {
        ++stats.budgetStops;
        ResetArm(Waiting,StopCause::Budget);
        return false;
    }
    const bool probe=local.previousTarget!=f.camera || now>=local.nextProbe;
    if (!armed && !probe) return false;
    if (!guard.Stable(f,now)) {
        if (!armed) return false;
        ++stats.drift;
        ++stats.rejected;
        const bool stale=guard.last && !Fresh(guard.last,now);
        ResetArm(Invalid,stale?StopCause::GridGap:StopCause::Drift,stale?now-guard.last:0);
        return false;
    }
    if (f.camera!=local.compactTarget || !armed || !stats.compact) {
        local.compactTarget=f.camera;
        local.holding=local.lost=false;
        stats.holding=false;
    }
    if (f.camera==f.player && !probe) return false;
    measure.active=armed && f.camera!=f.player;
    Requests native{},pins{};
    Id tracked[128]{};
    Point source{};
    ++stats.walks;
    unsigned issue=0;
    if (!Read(uintptr_t(pos),source) || !Near({source.x,source.z},f.feet,2.f)) issue=1;
    else if (!Inventory(h,tracked)) issue=2;
    else if (!Read(uintptr_t(incoming),native)) issue=3;
    else if (!Plan(native,tracked,h.count,f.player,out,pins)) issue=4;
    else if (armed && f.camera!=f.player && !pins.Covers(guard.pins)) issue=5;
    stats.planStatus=issue;
    if (probe) {
        local.nextProbe=now+250;
        local.previousTarget=f.camera;
        stats.dx=X(f.camera)-X(f.player);
        stats.dz=Z(f.camera)-Z(f.player);
    }
    if (issue) {
        ++stats.planErrors;
        if (armed) { ++stats.rejected; ResetArm(Capacity,StopCause::Inventory); }
        return false;
    }
    stats.walked+=h.count;
    if (probe) {
        local.Compare(tracked,h.count);
        bool present=false;
        for (size_t i=0;i<h.count;++i) present|=tracked[i]==f.camera;
        ++stats.probes;
        if (present) ++stats.hits;
        stats.targetTracked=present;
    }
    if (!armed || f.camera==f.player) return false;
    stats.protectedCount=unsigned(pins.count);
    guard.pins=pins;
    // Let the engine discover the exact camera tile first. Only then try
    // keeping that one tile beside the native player footprint. Never guess a
    // variant, retain the previous camera tile or consume the four spare slots.
    // A lost tile latches normal streaming for the rest of this tile visit.
    if (stats.compact && !local.lost) {
        const bool present=std::find(tracked,tracked+h.count,f.camera)!=tracked+h.count;
        if (present && out.Pin(f.camera)) {
            local.holding=true;
            t.hold=true;
        } else if (local.holding || present) {
            if (present) ++stats.unavailable;
            else ++stats.fallback;
            local.lost=true;
            local.holding=false;
        }
    }
    t.pins=pins;
    t.changed=true;
    return true;
}
uintptr_t OnPrepare(void* grid,const Point* pos,uint8_t valid,const Requests* incoming) {
    Requests extra{};
    const bool change=uintptr_t(_ReturnAddress())==base+0x66efae &&
        Select(uintptr_t(grid),pos,valid,incoming,extra);
    return prepare(grid,pos,valid,change?&extra:incoming);
}
XZ* Resolve(void* meta,XZ* result,const Point* pos,XZ* original) {
    ++stats.project;
    uint32_t area{};
    if (!Read(uintptr_t(meta)+12,area) || (area!=60 && area!=61)) return original;
    ++stats.projections[area-60];
    auto& t=local.ticket;
    if (!t.grid || uintptr_t(pos)!=t.grid+0xdb0 || (t.frame.player>>24)!=area ||
        t.epoch!=stats.epoch || !stats.attached) return original;
    // A prepare call authorizes one matching projection on this thread. Consume
    // it before validation so a failed read cannot redirect a later projection.
    const auto address=t.grid;
    t.grid=0;
    uintptr_t owner{};
    Point source{};
    XZ scale{};
    const auto now=GetTickCount64();
    auto& guard=local.guard;
    auto& f=t.frame;
    if (!Read(address+0xcd0,owner) || owner!=uintptr_t(meta) ||
        !Read(owner+0x64,scale) || !Near(scale,{256,256},.01f) ||
        !Read(uintptr_t(pos),source) || !Eligible(f,now) || original!=result) {
        ++stats.rejected;
        ResetArm(Invalid,StopCause::Projection);
        return original;
    }
    Point camera=source;
    camera.x+=f.delta.x;
    camera.z+=f.delta.z;
    XZ target{};
    project(meta,&target,&camera);
    const bool armed=stats.armed;
    if (!guard.Observe(f,now,{source.x,source.z},*result,target)) {
        if (!guard.observations) ++stats.mismatch;
        if (armed) { ++stats.rejected; ResetArm(Invalid,StopCause::Projection); }
        else stats.reason=Waiting;
        return original;
    }
    stats.lastReady=now;
    stats.reason=armed ? Centered : Ready;
    if (t.changed && armed && f.camera!=f.player) {
        if (SceneryBudget::control.BlockStream()) {
            ++stats.budgetStops;
            ResetArm(Waiting,StopCause::Budget);
            return original;
        }
        Requests kept{};
        if (!Read(address+0xd18,kept) || !kept.Covers(t.pins) || (t.hold && !kept.Has(f.camera)) ||
            !stats.armed || t.epoch!=stats.epoch) {
            ++stats.pinErrors;
            ++stats.rejected;
            ResetArm(Invalid,StopCause::Pins);
        } else if (t.hold) {
            stats.holding=true;
            ++stats.holds;
            stats.reason=Shifting;
        } else {
            // Only the native search's two-float output is redirected. Original
            // world position, vertical tests, current map and actors stay intact.
            *result=target;
            stats.holding=false;
            ++stats.redirected;
            stats.reason=Shifting;
        }
    }
    return original;
}
XZ* OnProject(void* meta,XZ* result,const Point* pos) {
    auto original=project(meta,result,pos);
    if (uintptr_t(_ReturnAddress())!=base+0x639b1d) return original;
    return Resolve(meta,result,pos,original);
}
unsigned State() {
    const auto sample=stats.lastSample.load();
    if (!Fresh(sample,GetTickCount64())) return Idle;
    auto why=stats.reason.load();
    if ((why==Ready || why==Centered || why==Shifting) &&
        !Fresh(stats.lastReady,GetTickCount64())) return Waiting;
    return why;
}
void Report(const char* source) {
    const auto n=stats.prepare.load();
    const auto active=stats.activeCalls.load();
    const double us=1000000./Frequency();
    LOG_INFO("grid.work source=%s offset=%d/%d probes=%llu hits=%llu walks=%llu nodes=%llu issue=%u plan_errors=%llu pin_errors=%llu mismatch=%llu drift=%llu active_calls=%llu active_mean_us=%.3f",
        source,stats.dx.load(),stats.dz.load(),stats.probes.load(),stats.hits.load(),stats.walks.load(),stats.walked.load(),
        stats.planStatus.load(),stats.planErrors.load(),stats.pinErrors.load(),stats.mismatch.load(),stats.drift.load(),
        active,active?stats.activeTicks.load()*us/active:0.);
    const auto stop=stats.lastStop.load();
    LOG_INFO("grid.stop source=%s total=%llu last=\"%s\" age_ms=%llu limit_ms=200",
        source,stats.stops.load(),StopLabel(stop),stop>>8);
    LOG_INFO("grid.inventory source=%s comparisons=%llu entered=%llu left=%llu budget_stops=%llu",
        source,stats.comparisons.load(),stats.added.load(),stats.retired.load(),stats.budgetStops.load());
    LOG_INFO("grid.compact source=%s enabled=%d holding=%d held=%llu lost=%llu capacity=%llu levels=%u/%u/%u",
        source,int(stats.compact.load()),int(stats.holding.load()),stats.holds.load(),stats.fallback.load(),
        stats.unavailable.load(),stats.small.load(),stats.medium.load(),stats.large.load());
    LOG_INFO("grid.stats source=%s area=%u state=%u armed=%d prepare=%llu project=%llu m60=%u/%u/%u/%u m61=%u/%u/%u/%u eligible=%llu shifted=%llu pins=%u tracked_target=%u rejected=%llu failed=%u dropped=%llu prepare_mean_us=%.2f peak_us=%llu",
        source,stats.area.load(),State(),int(stats.armed.load()),n,stats.project.load(),
        stats.calls[0].load(),stats.projections[0].load(),stats.valid[0].load(),stats.tracked[0].load(),
        stats.calls[1].load(),stats.projections[1].load(),stats.valid[1].load(),stats.tracked[1].load(),
        stats.selected.load(),stats.redirected.load(),stats.protectedCount.load(),stats.targetTracked.load(),
        stats.rejected.load(),stats.failures.load(),stats.dropped.load(),n?stats.ticks.load()*us/n:0.,stats.peakUs.load());
}
}
void Sample(const Flight::Observation& s) {
    Fog::Camera(s.camera && s.player && s.playerBlock && !s.readFailed);
    if (!stats.attached) return;
    if (busy.test_and_set()) { ++stats.dropped; return; }
    const auto now=GetTickCount64();
    auto pack=[](Flight::Block b)->Id {
        return Id(b.area)<<24 | Id(b.x)<<16 | Id(b.z)<<8 | b.variant;
    };
    Frame f{};
    f.ms=now;
    if (s.playerBlock && !s.readFailed) f.player=pack(*s.playerBlock);
    if (s.mapStatus==Flight::MapStatus::Estimated && s.cameraTile && s.player && s.camera) {
        f.camera=pack(*s.cameraTile);
        f.delta={s.camera->x-s.player->x,s.camera->z-s.player->z};
        f.feet={s.player->x,s.player->z};
    }
    const bool field=Eligible(f,now);
    if (!stats.lastSample.load() || f.player!=snapshot.player || !Fresh(snapshot.ms,now) || field!=Eligible(snapshot,snapshot.ms) ||
        (!field && stats.armed)) {
        const bool stale=snapshot.ms && !Fresh(snapshot.ms,now);
        ResetArm(field ? Waiting : f.player && (f.player>>24)<60 ? Interior : Outside,
                 stale?StopCause::SampleGap:StopCause::Field,stale?now-snapshot.ms:0);
    }
    snapshot=f;
    stats.area=f.player>>24;
    stats.lastSample=now;
    busy.clear();
}
void Stop() {
    Fog::Stop();
    ResetArm(Idle,StopCause::Freecam);
    stats.area=0;
    stats.lastSample=0;
}
void Pump() {
    Fog::Pump();
    if (!stats.attached) return;
    const auto now=GetTickCount64();
    const auto sample=stats.lastSample.load(),ready=stats.lastReady.load();
    const auto checked=GetTickCount64();
    if (stats.armed && !Fresh(sample,checked)) ResetArm(Waiting,StopCause::SampleGap,checked-sample);
    else if (stats.armed && !Fresh(ready,checked)) ResetArm(Waiting,StopCause::GridGap,checked-ready);
    static uint64_t next{};
    static unsigned previous=~0u;
    const unsigned state=State()+16*stats.armed.load()+32*stats.area.load()+
        4096u*(unsigned(stats.dx.load()+8)+16u*unsigned(stats.dz.load()+8)+256u*stats.targetTracked.load());
    if (now>=next || (state!=previous && now+9000>=next)) {
        Report(state!=previous?"transition":"periodic");
        previous=state;
        next=now+10000;
    }
}
void Attach() {
    if (stats.attached) return;
    base=uintptr_t(GetModuleHandleW(nullptr));
    Fog::Attach(base);
    if (!Compatible()) { LOG_WARN("grid.attach result=unsupported fallback=native"); return; }
    auto install=[](unsigned i,uintptr_t rva,auto target,auto& saved) {
        auto address=reinterpret_cast<void*>(base+rva);
        auto result=MH_CreateHook(address,reinterpret_cast<void*>(target),reinterpret_cast<void**>(&saved));
        if (result==MH_OK) {
            hooks[i]=address;
            result=MH_EnableHook(address);
        }
        if (result!=MH_OK) LOG_WARN("grid.attach stage=%u status=%d fallback=native",i,int(result));
        return result==MH_OK;
    };
    if (!install(0,0x633000,OnProject,project) || !install(1,0x63a940,OnPrepare,prepare)) {
        Detach();
        return;
    }
    stats.attached=true;
    LOG_INFO("grid.attach result=observe probe_ms=250 revision=2 build=ww2720 limit_m=768 expiry_ms=200 stable_updates=30 request_limit=28");
}
void Detach() {
    Fog::Detach();
    if (stats.attached.exchange(false)) { Stop(); Report("detach"); }
    for (int i=1;i>=0;--i) if (hooks[i]) {
        auto result=MH_RemoveHook(hooks[i]);
        if (result!=MH_OK) LOG_WARN("grid.detach stage=%d status=%d",i,int(result));
        else hooks[i]=nullptr;
    }
}
void Panel() {
    static ImHelpers::LayoutLog layout;
    layout.Observe("Features/FieldGrid",ImGui::CalcTextSize("Stream around camera (test)").x);
    ImGui::Separator();
    if (!stats.attached) { ImGui::TextWrapped("Field grid unavailable. Native streaming."); return; }
    ImGui::TextWrapped("Field grid   %s",stats.holding && State()==Shifting?
        "Holding camera tile with native center.":Explain(State()));
    bool on=stats.armed;
    const bool blocked=SceneryBudget::control.BlockStream();
    if (blocked) ImGui::TextWrapped("GPU budget guard active. Re-enable streaming when clear.");
    ImGui::BeginDisabled(!on && (State()!=Ready || blocked));
    if (ImGui::Checkbox("Stream around camera (test)",&on)) {
        if (on && State()==Ready) stats.armed=true;
        else ResetArm(Waiting,StopCause::Manual);
        Report("menu");
    }
    ImGui::EndDisabled();
    ImHelpers::Tooltip("Stationary player only. 768 m horizontal limit. Disable before moving. Field maps only.");
    bool compact=stats.compact;
    if (ImGui::Checkbox("Keep only camera tile (test)",&compact)) {
        stats.compact=compact;
        Report("compact");
    }
    ImHelpers::Tooltip("After the game finds the camera tile, keep it with the player grid. Falls back to full streaming if lost. Requires streaming.");
    const auto stop=stats.lastStop.load();
    if (!on && stop && (stop&255)>unsigned(StopCause::Freecam)) {
        if (stop>>8) ImGui::TextWrapped("Streaming stopped: %s (%llu ms).",StopLabel(stop),stop>>8);
        else ImGui::TextWrapped("Streaming stopped: %s.",StopLabel(stop));
    }
    if (on && State()==Shifting) ImGui::TextWrapped("Player tiles protected   %u    Camera tile tracked   %s",
        stats.protectedCount.load(),stats.targetTracked.load()?"yes":"no");
}
}
#endif
