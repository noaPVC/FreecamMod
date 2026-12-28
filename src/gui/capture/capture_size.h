#pragma once
#include "utils/debug.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

namespace CaptureSize {
using Stamp = std::chrono::steady_clock::time_point;
struct Size {
    int w{}, h{};
    bool operator==(const Size&) const = default;
};
struct Rect {
    int x{}, y{}, w{}, h{};
    bool operator==(const Rect&) const = default;
};
constexpr std::array<Size,4> presets{{{2560,1440},{2944,1656},{3840,2160},{7680,4320}}};
constexpr int Custom=int(presets.size());
constexpr bool ValidSize(Size s) {
    return s.w>=640 && s.h>=360 && s.w<=8192 && s.h<=4320 &&
           s.w*2>=s.h && s.w<=s.h*4 && s.w*s.h<=7680*4320;
}
constexpr bool Large(Size s) { return ValidSize(s) && s.w*s.h>3840*2160; }
struct Target {
    uintptr_t id{};
    Size buffer{};
    bool windowed{};
    uint64_t frame{};
    Stamp observed{};
};
enum class Stage { Ready, Waiting, Confirm, Active, Restoring, RestoreFailed };
enum class Command : int { None=-1, Keep=-2, Restore=-3 };
struct Status {
    Stage stage = Stage::Ready;
    Size request{}, client{}, buffer{};
    const char* message = "Switch to windowed mode first.";
    Stamp deadline{};
};
struct Window {
    Rect outer;
    Size client;
    int left{}, top{};
};
struct Backend {
    virtual bool Inspect(uintptr_t id, Window& out) = 0;
    virtual bool Resize(uintptr_t id, Rect where) = 0;
};

class Session {
    Status state;
    Rect original{};
    uintptr_t id{};
    uint64_t lastFrame{};
    Stamp began{};
    unsigned attempts{};
    void Ready(const char* message) {
        id=0;
        state={};
        state.message=message;
    }
    void Restore(Backend& api, Stamp now, const char* source) {
        state.stage=Stage::Restoring;
        state.message="Restoring the original window...";
        state.deadline=now+std::chrono::seconds(2);
        ++attempts;
        bool sent=api.Resize(id, original);
        LOG_INFO("capture.restore source=%s queued=%d attempt=%u elapsed_ms=%.2f",source,sent,attempts,
                 std::chrono::duration<double,std::milli>(now-began).count());
    }
public:
    const Status& View() const { return state; }
    void Shutdown(Backend& api, Stamp now) {
        if(id) Restore(api,now,"unload");
        Ready("Capture ended.");
    }
    // Called only by the mod worker. No camera state or swap-chain mutators.
    void Update(Backend& api, Target t, Stamp now, int request, Size custom={}) {
        using namespace std::chrono_literals;
        const bool current=t.id && t.windowed && now>=t.observed && now-t.observed<=1500ms;
        if(!id) {
            state.buffer=t.buffer;
            if(request<0) return;
            const auto target=request<Custom ? presets[request] : custom;
            if(request>Custom || !ValidSize(target)) {
                Ready("Unsupported capture dimensions.");
                LOG_WARN("capture.request source=menu outcome=rejected reason=dimensions width=%d height=%d",target.w,target.h);
                return;
            }
            Window win{};
            if(!current || !t.buffer.w || !t.buffer.h ||
               !api.Inspect(t.id,win) || win.client.w<=0 || win.client.h<=0 ||
               win.outer.w<win.client.w || win.outer.h<win.client.h) {
                Ready("Cannot resize. Use a normal, unmaximized game window.");
                LOG_WARN("capture.request source=menu outcome=rejected reason=window current=%d",current);
                return;
            }
            LOG_INFO("capture.size source=menu custom=%d width=%d height=%d aspect=%.4f",request==Custom,
                     target.w,target.h,double(target.w)/target.h);
            if(win.client==target && t.buffer==target) {
                state.message="Already at this size.";
                LOG_INFO("capture.request source=menu outcome=unchanged");
                return;
            }
            const Rect dest{win.left,win.top,target.w+(win.outer.w-win.client.w),
                            target.h+(win.outer.h-win.client.h)};
            if(!api.Resize(t.id,dest)) {
                Ready("Windows declined the resize.");
                LOG_WARN("capture.request source=menu outcome=failed");
                return;
            }
            id=t.id;
            began=now;
            original=win.outer;
            attempts=0;
            lastFrame=t.frame;
            state={Stage::Waiting,target,win.client,t.buffer,"Checking window and DXGI buffer...",now+5s};
            LOG_INFO("capture.request source=menu outcome=queued width=%d height=%d old_w=%d old_h=%d",
                     target.w,target.h,win.client.w,win.client.h);
            return;
        }
        Window win{};
        const bool readable=api.Inspect(id,win);
        if(readable) state.client=win.client;
        if(id==t.id) state.buffer=t.buffer;
        if(state.stage==Stage::Restoring || state.stage==Stage::RestoreFailed) {
            if(readable && win.outer==original && (attempts>0 && now>=state.deadline-1800ms)) {
                LOG_INFO("capture.restore outcome=verified attempts=%u client_w=%d client_h=%d",attempts,
                         win.client.w,win.client.h);
                Ready("Original window restored.");
                return;
            }
            if(request==int(Command::Restore)) { attempts=0; Restore(api,now,"retry"); }
            else if(state.stage==Stage::Restoring && now>=state.deadline) {
                if(attempts<2) Restore(api,now,"timeout");
                else {
                    state.stage=Stage::RestoreFailed;
                    state.message="Window restore unconfirmed. Return to windowed mode and retry.";
                    LOG_WARN("capture.restore outcome=unconfirmed attempts=%u",attempts);
                }
            }
            return;
        }
        if(request==int(Command::Restore)) {Restore(api,now,"menu"); return;}
        if(!current || id!=t.id || !readable) {
            Restore(api,now,"window_changed");return;
        }
        const bool exact=win.client==state.request && t.buffer==state.request && t.frame!=lastFrame;
        if(state.stage==Stage::Waiting) {
            if(now>=state.deadline) {
                LOG_WARN("capture.verify outcome=timeout client_w=%d client_h=%d buffer_w=%d buffer_h=%d",
                         win.client.w,win.client.h,t.buffer.w,t.buffer.h);
                Restore(api,now,"mismatch");
            } else if(exact) {
                state.stage=Stage::Confirm;
                state.message="Window and DXGI buffer match. Keep or restore.";
                state.deadline=now+15s;
                LOG_INFO("capture.verify outcome=matched width=%d height=%d ms=%.2f",t.buffer.w,t.buffer.h,
                         std::chrono::duration<double,std::milli>(now-began).count());
            }
        } else if(!exact) {
            Restore(api,now,"size_changed");
        } else if(state.stage==Stage::Confirm) {
            if(now>=state.deadline) Restore(api,now,"confirmation_timeout");
            else if(request==int(Command::Keep)) {
                state.stage=Stage::Active;
                state.message="Capture size active.";
                LOG_INFO("capture.keep source=menu outcome=active width=%d height=%d",t.buffer.w,t.buffer.h);
            }
        }
    }
};
}
