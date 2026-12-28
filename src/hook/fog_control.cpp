#ifdef FREECAM_GRID
#include "hook/fog_control.h"
#include "core/features/flight_observation.h"
#include "utils/windows_lean.h"
#include "utils/debug.h"
#include "gui/helpers.h"
#include <MinHook.h>
#include <intrin.h>
#include <atomic>
#include <cmath>
#include <cstring>

namespace Fog {
namespace {
// WW 2.7.2.0. This renderer input is the result of the GPARAM blend,
// not the editable weather bank. Last source read is a DWORD at 0x124.
struct Input {
    uint8_t enabled;
    uint8_t prefix[0x3f];
    float fixed;
    uint8_t between[0x1c];
    float height;
    uint8_t tail[0xc4];
};
static_assert(offsetof(Input,fixed)==0x40 && offsetof(Input,height)==0x60 && sizeof(Input)==0x128);
constexpr int Default=50;
constexpr uintptr_t Setter=0x1c5f220, ReturnSite=0x1a1fb0a;
using Submit=void(*)(void*,const Input*);
Submit original{};
void* address{};
uintptr_t expected{};
std::atomic<bool> attached{};
std::atomic<int> level{Default};
std::atomic<uint64_t> cameraMs{},seen{},changed{},invalid{},unexpected{},elapsed{},expired{};
std::atomic<float> lastFixed{},lastHeight{};
std::atomic<unsigned> lastEnabled{};
std::atomic<int> lastLevel{Default};
std::atomic<uint64_t> measured{};
std::atomic<bool> resetPending{};

template<size_t N>
bool Match(uintptr_t location, const char (&bytes)[N]) {
    char actual[N-1];
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(location),actual,sizeof actual,nullptr)
        && std::memcmp(actual,bytes,sizeof actual)==0;
}
bool Layout(uintptr_t base) {
    return base && Flight::DetectBuild()==Flight::Build::Ww2720 &&
        Match(base+0x1a1faf2,"\xe8\x79\xac\x1a\x00\x49\x8d\x8e\x20\xbf\x00\x00\x48\x8d\x95\xe0\x01\x00\x00\xe8\xa6\xf7\x0e\x00") &&
        Match(base+0x1b0f2b0,"\x48\x8b\x49\x18\x48\x85\xc9\x0f\x85\x63\xff\x14\x00\xc3") &&
        Match(base+Setter,"\x48\x89\x5c\x24\x08\x57\x48\x83\xec\x20\x80\xb9\xd0\x01\x00\x00\x00") &&
        Match(base+0x1c5f2a0,"\x8b\x42\x40\x89\x81\x08\x02\x00\x00") &&
        Match(base+0x1c5f2e8,"\x8b\x42\x60\x89\x81\x28\x02\x00\x00") &&
        Match(base+0x1c5f4b9,"\x8b\x87\x24\x01\x00\x00\x89\x83\xac\x02\x00\x00\xe8\xe6\x36\x00\x00");
}
bool Fresh(uint64_t ms) {
    return ms && GetTickCount64()-ms<=500;
}
bool Valid(float x) { return std::isfinite(x) && x>=0.f && x<=10000.f; }

// No scene scans, persistent renderer writes, new allocation or logging here.
void Forward(void* renderer,const Input* native,uintptr_t caller) {
    if (caller!=expected || !attached.load(std::memory_order_relaxed)) {
        unexpected.fetch_add(1,std::memory_order_relaxed);
        return original(renderer,native);
    }
    const auto seq=seen.fetch_add(1,std::memory_order_relaxed);
    const int value=level.load(std::memory_order_relaxed);
    if ((seq&31)==0 && native) {
        lastEnabled.store(native->enabled,std::memory_order_relaxed);
        lastFixed.store(native->fixed,std::memory_order_relaxed);
        lastHeight.store(native->height,std::memory_order_relaxed);
    }
    if (value==Default) return original(renderer,native);
    if (!Fresh(cameraMs.load())) {
        ++expired;
        return original(renderer,native);
    }
    if (!native || native->enabled>1 || !Valid(native->fixed) || !Valid(native->height)
        || value<0 || value>100) {
        ++invalid;
        return original(renderer,native);
    }
    if (!native->enabled) return original(renderer,native);
    LARGE_INTEGER start{},end{};
    const bool sample=(seq&31)==0;
    if (sample) QueryPerformanceCounter(&start);
    // Start from the current weather blend on every call. Scaling a cached
    // result would compound the multiplier and make Reset restore stale fog.
    alignas(16) Input copy;
    std::memcpy(&copy,native,sizeof copy);
    const float multiplier=float(value)/Default;
    copy.fixed*=multiplier;
    copy.height*=multiplier;
    // Keep the map's rendering mode at zero. Disabling volumetrics here
    // exposed moving white sheets of mist in the Forbidden Lands.
    // Zeroing the densities alone keeps the same composition as 1%.
    changed.fetch_add(1,std::memory_order_relaxed);
    if (sample) {
        QueryPerformanceCounter(&end);
        elapsed.fetch_add(end.QuadPart-start.QuadPart,std::memory_order_relaxed);
        measured.fetch_add(1,std::memory_order_relaxed);
    }
    original(renderer,&copy);
}
void OnSubmit(void* renderer,const Input* native) {
    Forward(renderer,native,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
void Report(const char* source) {
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    const int value=level.load();
    LOG_INFO("fog.stats source=%s level=%d scale=%.2f camera=%d enabled=%u fixed=%.6g height=%.6g seen=%llu changed=%llu invalid=%llu expired=%llu unexpected=%llu samples=%llu sampled_copy_us=%.2f",
        source,value,double(value)/Default,int(Fresh(cameraMs)),lastEnabled.load(),lastFixed.load(),lastHeight.load(),
        seen.load(),changed.load(),invalid.load(),expired.load(),unexpected.load(),measured.load(),elapsed.load()*1.e6/frequency.QuadPart);
}
}
void Attach(uintptr_t image) {
    if (address) return;
    if (!Layout(image)) { LOG_WARN("fog.attach result=unsupported fallback=native"); return; }
    expected=image+ReturnSite;
    auto target=reinterpret_cast<void*>(image+Setter);
    auto result=MH_CreateHook(target,reinterpret_cast<void*>(OnSubmit),reinterpret_cast<void**>(&original));
    if (result==MH_OK) {
        address=target;
        result=MH_EnableHook(target);
    }
    if (result!=MH_OK) {
        LOG_WARN("fog.attach result=failed status=%d fallback=native",int(result));
        Detach();
        return;
    }
    attached=true;
    LOG_INFO("fog.attach result=ready build=ww2720 mode=density_only level=50 max_scale=2 ttl_ms=500 sample_every=32 bytes=296");
}
void Detach() {
    Stop();
    if (attached.exchange(false)) Report("detach");
    if (address) {
        auto result=MH_RemoveHook(address);
        if (result==MH_OK) address=nullptr;
        else LOG_WARN("fog.detach status=%d",int(result));
    }
}
void Stop() {
    cameraMs=0;
    if (level.exchange(Default)!=Default) resetPending=true;
}
void Camera(bool valid) {
    if (!valid) return Stop();
    cameraMs.store(GetTickCount64(),std::memory_order_relaxed);
}
void Pump() {
    if (!attached) return;
    static uint64_t next{};
    const auto now=GetTickCount64();
    const int value=level.load();
    if (resetPending.exchange(false)) {
        Report("camera_stop");
        lastLevel=value;
        next=now+10000;
    } else if (value!=lastLevel || now>=next) {
        Report(value!=lastLevel?"menu":"periodic");
        lastLevel=value;
        next=now+10000;
    }
}
void Panel() {
    if (!ImGui::CollapsingHeader("Volumetric fog")) return;
    static ImHelpers::LayoutLog layout;
    layout.Observe("Features/VolumetricFog",ImGui::CalcTextSize("Density  100%").x);
    if (!attached || !seen) {
        ImGui::TextWrapped("Fog input unavailable. Using game settings.");
        return;
    }
    const bool ready=Fresh(cameraMs);
    if (!ready) ImGui::TextWrapped("Enable Freecam to adjust fog.");
    else if (!lastEnabled) ImGui::TextWrapped("Volumetric fog is off in this scene.");
    int value=level.load();
    ImGui::BeginDisabled(!ready);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderInt("##fog-density",&value,0,100,"Density  %d%%",ImGuiSliderFlags_AlwaysClamp))
        level=value;
    ImHelpers::Tooltip("Scales the live weather and map settings. Separate mist effects may remain.");
    ImGui::TextWrapped("0%% clear    50%% map default    100%% double");
    if (ImGui::Button("Clear fog")) level=0;
    ImGui::SameLine();
    if (ImGui::Button("Reset fog")) level=Default;
    ImHelpers::Tooltip("Restore the live map density. Also resets when Freecam stops.");
    ImGui::EndDisabled();
}
}
#endif
