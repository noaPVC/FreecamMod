#include "hook/shot_visibility.h"
#include "hook/shot_models.h"
#include "gui/helpers.h"
#include <MinHook.h>
#include <atomic>
#include <chrono>
#include <intrin.h>

namespace ShotVisibility {
namespace {
using Clock = std::chrono::steady_clock;
using Submit = void(*)(void*, void*);
using Query = bool(*)(void*);
using SetVisible = void(*)(void*, bool);
using Release = void(*)(void*);
Submit submit{};
Query query{};
Release unlinkNode{};
SetVisible setParticle{}, setAuxiliary{};
uintptr_t image{}, worldSlot{};

constexpr unsigned Enabled = 8, Mask = 7, Generation = 16, Session = ~15u;
constexpr unsigned SlotCount = 8192, Probes = 16, IntervalMs = 32;
std::atomic<unsigned> supported{}, state{}, pending{};
std::atomic<uint64_t> heartbeat{}, permittedUntil{};
std::atomic<Status> status{Status::Off};
std::atomic<bool> changed{};

// Keep MinHook's original entry points alive while callbacks finish on normal
// unload. Separate cache lines avoid contention between model and FX workers.
struct alignas(64) Calls { std::atomic<unsigned> count{}; };
Calls modelCalls, queryCalls, unlinkCalls;
struct Call {
    Calls& active;
    explicit Call(Calls& calls) : active(calls) { ++active.count; }
    ~Call() { --active.count; }
};

struct Metrics {
    std::atomic<uint64_t> scans{}, failed{}, ignored{}, stale{}, full{}, busy{}, submits{}, local{}, others{};
    std::atomic<uint64_t> queries{}, matches{}, hidden{}, restored{}, retired{}, passed{}, invalid{}, draw{};
    std::atomic<uint64_t> placed{}, detached{}, attached{}, loose{}, scanUs{}, maxUs{}, transitions{};
    std::atomic<unsigned> actors{}, models{};
} metrics;

struct Cost {
    std::atomic<uint64_t> samples{}, ns{};
    struct Timer {
        Cost& cost;
        const Clock::time_point start;
        Timer(Cost& c, uint64_t count) : cost(c), start(count%256 == 1 ? Clock::now() : Clock::time_point{}) {}
        ~Timer() {
            if (start == Clock::time_point{}) return;
            cost.ns += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
            ++cost.samples;
        }
    };
};
Cost lookupCost, filterCost;

// The worker writes an idle bank and publishes it in one step. A renderer
// pins the current bank, then checks publication again before reading it.
// Sequential consistency is intentional for the pin and publish protocol.
struct Bank { Models models; std::atomic<unsigned> readers{}; };
Bank buffers[3];
std::atomic<Bank*> published{buffers};

bool Fresh(uint64_t now) {
    auto last = heartbeat.load(std::memory_order_relaxed);
    return last && now <= last + MaxAgeMs && now < permittedUntil.load(std::memory_order_relaxed);
}

// The render callback never follows a snapshot pointer into game memory. The
// native model submission is void and already has a no-submission return path.
void OnModel(void* display, void* context) {
    Call call(modelCalls);
    const auto request = state.load(std::memory_order_relaxed);
    if (request & Characters) {
        Cost::Timer timer(lookupCost, ++metrics.submits);
        unsigned group{};
        const auto now = GetTickCount64();
        if (!Fresh(now)) ++metrics.stale;
        else {
            for (int attempt = 0; attempt < 2; ++attempt) {
                auto bank = published.load();
                ++bank->readers;
                if (bank != published.load()) {
                    --bank->readers;
                    if (attempt) ++metrics.busy;
                    continue;
                }
                const auto& models = bank->models;
                if (models.generation == (request & Session) && models.status == Status::Ready &&
                    now <= models.stamp + MaxAgeMs)
                    group = models.Lookup(uintptr_t(display)) & request;
                --bank->readers;
                break;
            }
        }
        if (group) {
            if (group == Local) ++metrics.local;
            else ++metrics.others;
            return;
        }
    }
    submit(display, context);
}

// MapItemManImpl emits 6100 + type for placed treasures, 6200 + type for
// detached drops and 6300 + type for attached drops. The loose-item branch
// uses six individual IDs. Only include IDs present in the stock FXR bundle.
bool IsPickup(uint32_t id) {
    switch (id) {
    case 500: case 501: case 502: case 503: case 504: case 506:
    case 6100: case 6101: case 6102: case 6103: case 6109: case 6110:
    case 6200: case 6201: case 6202: case 6203: case 6210:
    case 6300: case 6301: case 6302: case 6303:
        return true;
    default: return false;
    }
}

// One ticket per emitter hidden by this mod. Keys are compared only, never
// dereferenced. Unlink retires the key before native storage can be reused.
// A full probe window always leaves the new emitter alone.
std::atomic<uintptr_t> tickets[SlotCount]{};
bool Ticket(uintptr_t key, bool acquire) {
    const auto hash = ((key >> 3) * 11400714819323198485ull) >> 51;
    for (unsigned i = 0; i < Probes; ++i) {
        auto& slot = tickets[(hash+i) % SlotCount];
        uintptr_t expected = acquire ? 0 : key;
        if (slot.load(std::memory_order_relaxed) == expected &&
            slot.compare_exchange_strong(expected, acquire ? key : 0)) {
            if (acquire) ++pending;
            else --pending;
            return true;
        }
    }
    return false;
}
void OnUnlink(void* node) {
    Call call(unlinkCalls);
    if (pending.load(std::memory_order_relaxed) && Ticket(uintptr_t(node), false)) ++metrics.retired;
    unlinkNode(node);
}

struct Effect { uint32_t id, flags; };
bool Inspect(uintptr_t node, const Layout::Emitter& type, Effect& out) {
    // At the native query, the caller owns the live node and effect. Keep
    // potentially stale memory outside the exception region's side effects.
    __try {
        if (!Pointer(node) || *reinterpret_cast<const uintptr_t*>(node) != image + type.table)
            return false;
        const auto owner = *reinterpret_cast<const uintptr_t*>(node + 0x18);
        if (!Pointer(owner)) return false;
        out.id = *reinterpret_cast<const uint32_t*>(owner);
        out.flags = *reinterpret_cast<const uint32_t*>(owner + 0x80);
        return true;
    } __except(GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ?
        EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

bool Visibility(void* node, uintptr_t caller) {
    const bool native = query(node);
    const bool requested = (state.load(std::memory_order_relaxed) & Pickups) != 0;
    if (!requested && !pending.load(std::memory_order_relaxed)) return native;
    const bool draw = caller == Layout::DrawReturn;
    const bool particle = caller == Layout::Particle.queryReturn || draw;
    if (!particle && caller != Layout::Auxiliary.queryReturn) return native;
    Cost::Timer timer(filterCost, ++metrics.queries);
    Effect effect{};
    const auto key = uintptr_t(node);
    if (!Inspect(key, particle ? Layout::Particle : Layout::Auxiliary, effect)) {
        ++metrics.invalid;
        return native;
    }
    if (!IsPickup(effect.id)) return native;
    ++metrics.matches;
    const bool hide = requested && Fresh(GetTickCount64());
    // The draw query is read-only, including during a paused simulation.
    if (draw) {
        if (hide) ++metrics.draw;
        return native && !hide;
    }
    // Call the emitter's own visibility method only at its update query.
    // This also updates existing particles. Never change the owning effect,
    // map item, parent visibility, collection logic or event flags.
    auto set = particle ? setParticle : setAuxiliary;
    const bool active = (effect.flags & 5u) == 1;
    if (hide && active && !native) return false;
    // A native visibility change supersedes our prior ticket.
    const bool ours = pending.load(std::memory_order_relaxed) && Ticket(key, false);
    if (!active || native) {
        if (ours) ++metrics.retired;
        if (!hide || !native || !active) { ++metrics.passed; return native; }
        if (!Ticket(key, true)) { ++metrics.full; return native; }
        set(node, false);
        ++metrics.hidden;
        if (effect.id < 6100) ++metrics.loose;
        else if (effect.id < 6200) ++metrics.placed;
        else if (effect.id < 6300) ++metrics.detached;
        else ++metrics.attached;
        return false;
    }
    if (ours) {
        set(node, true);
        ++metrics.restored;
        return true;
    }
    ++metrics.passed;
    return native;
}

bool OnVisible(void* node) {
    Call call(queryCalls);
    return Visibility(node, uintptr_t(_ReturnAddress()) - image);
}

void SetStatus(Status next) {
    if (status.exchange(next) != next) {
        ++metrics.transitions;
        changed = true;
    }
}

void Scan(unsigned request, uint64_t now) {
    auto start = Clock::now();
    Bank* idle{};
    for (auto& bank : buffers) {
        if (&bank != published.load() && !bank.readers.load()) { idle = &bank; break; }
    }
    if (!idle) { ++metrics.busy; return; }
    auto& next = idle->models;
    next.Scan(image, worldSlot, request);
    next.generation = request & Session;
    next.stamp = now;
    ++metrics.scans;
    metrics.failed += next.failed;
    metrics.ignored += next.ignored;
    metrics.models = next.size;
    metrics.actors = next.actors;
    if (next.status == Status::Capacity) ++metrics.full;
    if (request != state.load()) return;
    published.store(idle);
    SetStatus(next.status);
    permittedUntil = next.status == Status::Ready ? now + MaxAgeMs : 0;
    const uint64_t us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count();
    metrics.scanUs += us;
    if (us > metrics.maxUs) metrics.maxUs = us;
}

void Report(const char* source) {
    auto scans = metrics.scans.load();
    LOG_INFO("visibility.models source=%s status=%s mask=%u scans=%llu mean_us=%.1f max_us=%llu actors=%u models=%u read_failed=%llu ignored=%llu submissions=%llu player_skipped=%llu others_skipped=%llu stale=%llu busy=%llu capacity_drops=%llu",
        source, Describe(status), state.load() & Mask, scans, scans ? double(metrics.scanUs.load())/scans : 0.,
        metrics.maxUs.load(), metrics.actors.load(), metrics.models.load(), metrics.failed.load(), metrics.ignored.load(),
        metrics.submits.load(), metrics.local.load(), metrics.others.load(), metrics.stale.load(), metrics.busy.load(), metrics.full.load());
    LOG_INFO("visibility.pickups source=%s queries=%llu matched=%llu hidden=%llu restored=%llu retired=%llu native=%llu draw_skipped=%llu invalid=%llu pending=%u placed=%llu detached=%llu attached=%llu loose=%llu",
        source, metrics.queries.load(), metrics.matches.load(), metrics.hidden.load(), metrics.restored.load(),
        metrics.retired.load(), metrics.passed.load(), metrics.draw.load(), metrics.invalid.load(), pending.load(),
        metrics.placed.load(), metrics.detached.load(), metrics.attached.load(), metrics.loose.load());
    LOG_INFO("visibility.cost source=%s sample_every=256 lookup_samples=%llu lookup_ns=%llu filter_samples=%llu filter_ns=%llu status_changes=%llu",
        source, lookupCost.samples.load(), lookupCost.ns.load(), filterCost.samples.load(), filterCost.ns.load(), metrics.transitions.load());
}

bool Select(Target target, bool hide) {
    auto before = state.load();
    const unsigned after = hide ? before | target : before & ~unsigned(target);
    const bool accepted = (before & Enabled) && (supported.load() & target) && state.compare_exchange_strong(before, after);
    if (accepted) changed = true;
    LOG_INFO("visibility.change source=menu target=%s hide=%d result=%s mask=%u",
        target == Local ? "player" : target == Others ? "enemies_npcs" : "pickups",
        int(hide), accepted ? "accepted" : "unavailable", state.load() & Mask);
    return accepted;
}

struct Hook {
    void* target{};
    bool Install(uintptr_t offset, void* detour, void** original) {
        auto addr = reinterpret_cast<void*>(image + offset);
        auto result = MH_CreateHook(addr, detour, original);
        if (result == MH_OK) {
            target = addr;
            result = MH_EnableHook(addr);
            if (result == MH_OK) return true;
            Remove();
        }
        LOG_WARN("visibility.attach source=startup rva=%x status=%d result=native", unsigned(offset), int(result));
        return false;
    }
    void Disable() {
        if (!target) return;
        const auto result = MH_DisableHook(target);
        if (result != MH_OK && result != MH_ERROR_DISABLED)
            LOG_WARN("visibility.disable result=failed status=%d", int(result));
    }
    void Remove() {
        if (!target) return;
        const auto result = MH_RemoveHook(target);
        if (result != MH_OK) LOG_WARN("visibility.detach result=failed status=%d", int(result));
        else target = nullptr;
    }
} modelHook, queryHook, unlinkHook;
} // namespace

void Attach(bool supportedBuild, uintptr_t base, uintptr_t slot) {
    image = base;
    worldSlot = slot;
    const auto allowed = supportedBuild && base && slot ?
        Layout::Check(base, [base](uintptr_t offset, void* out, size_t length) {
            return Copy(base, offset, out, length);
        }) : 0u;
    unsigned ready{};
    if ((allowed & Characters) && modelHook.Install(Layout::ModelSubmit, (void*)OnModel, (void**)&submit))
        ready |= Characters;
    if (allowed & Pickups) {
        setParticle = reinterpret_cast<SetVisible>(base + Layout::Particle.setVisible);
        setAuxiliary = reinterpret_cast<SetVisible>(base + Layout::Auxiliary.setVisible);
        if (unlinkHook.Install(Layout::Unlink, (void*)OnUnlink, (void**)&unlinkNode) &&
            queryHook.Install(Layout::Visible, (void*)OnVisible, (void**)&query))
            ready |= Pickups;
        else unlinkHook.Remove();
    }
    supported = ready;
    Logger::Log(ready == Mask ? "INFO" : "WARN",
        "visibility.attach source=startup build_ok=%d layout=%u ready=%u default=0 actor_limit=%u model_limit=%u emitter_slots=%u probes=%u refresh_ms=%u ttl_ms=%u",
        int(supportedBuild), allowed, ready, ActorLimit, ModelLimit, SlotCount, Probes, IntervalMs, unsigned(MaxAgeMs));
}

void Camera(bool enabled) {
    if (!supported.load(std::memory_order_relaxed)) return;
    const auto previous = state.load(std::memory_order_relaxed);
    if (enabled) {
        heartbeat.store(GetTickCount64(), std::memory_order_relaxed);
        if (!(previous & Enabled)) state.fetch_or(Enabled);
    } else if (previous & Enabled) {
        const auto old = state.exchange((previous & Session) + Generation);
        permittedUntil = heartbeat = 0;
        if (old & Mask) {
            changed = true;
            LOG_INFO("visibility.change source=camera_off previous=%u mask=0 result=reset", old & Mask);
        }
    }
}

void Pump() {
    if (!supported.load()) return;
    static uint64_t nextScan{}, nextReport{}, earliest{};
    static unsigned prior{};
    const auto request = state.load();
    const auto now = GetTickCount64();
    if (!(request & Mask) || now > heartbeat.load() + MaxAgeMs) {
        permittedUntil = 0;
        SetStatus(Status::Off);
    } else if (prior != request || now >= nextScan) {
        Scan(request, now);
        nextScan = now + IntervalMs;
    }
    prior = request;
    if ((now >= earliest && changed.exchange(false)) || ((request & Mask || pending.load()) && now >= nextReport)) {
        Report("worker");
        nextReport = now + 10000;
        earliest = now + 1000;
    }
}

void Detach(bool processDetach) {
    supported = 0;
    state = 0;
    permittedUntil = 0;
    // Never wait or call into game nodes under loader lock. Allow live FX workers
    // a final update on explicit unload. No retained address is ever followed.
    if (processDetach) return;
    const auto start = GetTickCount64();
    while (pending.load() && GetTickCount64() - start < 250) Sleep(5);
    queryHook.Disable();
    unlinkHook.Disable();
    modelHook.Disable();
    while (queryCalls.count || unlinkCalls.count || modelCalls.count) Sleep(1);
    queryHook.Remove();
    unlinkHook.Remove();
    modelHook.Remove();
    Report("shutdown");
    Logger::Log(pending.load() ? "WARN" : "INFO",
        "visibility.detach source=shutdown result=%s pending=%u wait_ms=%llu",
        pending.load() ? "updates_missing" : "complete", pending.load(), GetTickCount64()-start);
}

void Panel() {
    if (!ImGui::CollapsingHeader("Shot visibility")) return;
    static ImHelpers::LayoutLog layout;
    layout.Observe("Features/ShotVisibility", ImGui::CalcTextSize("Hide enemies & NPCs").x +
        ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
    const unsigned available = supported.load();
    const unsigned current = state.load();
    auto option = [&](Target target, const char* label, const char* hint) {
        bool selected = (current & target) != 0;
        ImGui::BeginDisabled(!(available & target) || !(current & Enabled));
        if (ImGui::Checkbox(label, &selected)) Select(target, selected);
        ImGui::EndDisabled();
        ImHelpers::Tooltip(hint, ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayNormal);
    };
    option(Pickups, "Hide pickup glows", "Hide loot beams. Items can still be collected.");
    option(Local, "Hide player", "Hide your model and equipped parts.");
    option(Others, "Hide enemies & NPCs", "Includes other characters, allies and mounts. They can still act.");
    if (available != Mask) ImGui::TextWrapped("Some filters are unavailable on this build. See Log.");
    else if (!(current & Enabled)) ImGui::TextWrapped("Enable freecam first. Filters reset when it stops.");
    else if ((current & Mask) && status.load() != Status::Ready)
        ImGui::TextWrapped("Waiting for a single local player and valid model data (%s).", Describe(status));
    if (current & Pickups)
        ImGui::TextWrapped("If a pickup still glows, advance a frame or resume briefly.");
    else if (pending.load())
        ImGui::TextWrapped("Waiting for effect updates. Resume briefly before unloading.");
}
} // namespace ShotVisibility
