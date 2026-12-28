#pragma once
#include "capture_size.h"
#include "core/features/capture_projection.h"
#include "gui/helpers.h"
#include <dxgi.h>
#include <d3d12.h>
#include <wrl/client.h>

namespace CaptureSize {
using Clock = std::chrono::steady_clock;
class Win32Backend final : public Backend {
    bool OwnWindow(HWND w) const {
        DWORD pid=0;
        return w && GetWindowThreadProcessId(w,&pid) && pid==GetCurrentProcessId()
            && IsWindowVisible(w) && !(GetWindowLongPtrW(w,GWL_STYLE)&WS_CHILD);
    }
public:
    bool Inspect(uintptr_t id,Window& out) override {
        HWND w=reinterpret_cast<HWND>(id);
        RECT client{}, outer{};
        MONITORINFO m{sizeof(m)};
        if(!OwnWindow(w) || IsZoomed(w) || IsIconic(w) || !GetClientRect(w,&client) ||
           !GetWindowRect(w,&outer) || !GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&m))
            return false;
        out={{outer.left,outer.top,outer.right-outer.left,outer.bottom-outer.top},
            {client.right-client.left,client.bottom-client.top},m.rcWork.left,m.rcWork.top};
        return true;
    }
    bool Resize(uintptr_t id,Rect rect) override {
        HWND w=reinterpret_cast<HWND>(id);
        if(!OwnWindow(w)) return false;
        // Never block the worker waiting for the render or window thread.
        if(!SetWindowPos(w,nullptr,rect.x,rect.y,rect.w,rect.h,
              SWP_NOZORDER|SWP_NOACTIVATE|SWP_ASYNCWINDOWPOS|SWP_NOOWNERZORDER)) {
            LOG_WARN("capture.window outcome=failed error=%lu",GetLastError());
            return false;
        }
        return true;
    }
};
class Control {
    std::mutex guard;
    Target last{};
    Status view{};
    Session session;
    Win32Backend windows;
    int command=int(Command::None);
    Size requested{};
    std::atomic<bool> monitoring{false}, panel{false};
    uint64_t serial{};
    float previousRatio{};
    Stamp nextObserve{},nextPump{};
    std::atomic<unsigned> skipped{};
public:
    void Present(IDXGISwapChain* chain) {
        auto& projection=CaptureProjection::control;
        if(!chain || (!monitoring && !panel.exchange(false) && !projection.fit)) return;
        const auto now=Clock::now();
        if(now<nextObserve) return;
        nextObserve=now+std::chrono::milliseconds(200);
        DXGI_SWAP_CHAIN_DESC d{};
        if(FAILED(chain->GetDesc(&d))) return;
        Microsoft::WRL::ComPtr<ID3D12Resource> back;
        if(FAILED(chain->GetBuffer(0,IID_PPV_ARGS(&back)))) return;
        const auto size = back->GetDesc();
        std::unique_lock lock(guard,std::try_to_lock);
        if(!lock){++skipped;return;}
        last={reinterpret_cast<uintptr_t>(d.OutputWindow),{int(size.Width),int(size.Height)},
              d.Windowed!=FALSE,++serial,now};
        // An existing ultrawide buffer can already match the client. Never
        // require a window resize just to use that observed aspect.
        if (projection.fit && last.id && ValidSize(last.buffer))
            projection.Observe(last.buffer.w,last.buffer.h,projection.Now());
        else projection.buffer=0;
    }
    void Pump() {
        auto& projection=CaptureProjection::control;
        if(!monitoring && !projection.fit && !previousRatio) return;
        const auto now=Clock::now();
        if(now<nextPump) return;
        nextPump=now+std::chrono::milliseconds(60);
        const float ratio=projection.fit?projection.Ratio(projection.Now()):0.f;
        if (previousRatio!=ratio) {
            previousRatio=ratio;
            LOG_INFO("capture.projection source=worker buffer_ratio=%.4f applied=%u rejected=%u",ratio,
                projection.applied.load(),projection.rejected.load());
        }
        if(!monitoring) return;
        Target t;
        Size custom{};
        int cmd;
        {
            std::lock_guard lock(guard);
            t=last; custom=requested; cmd=command; command=int(Command::None);
        }
        session.Update(windows,t,now,cmd,custom);
        std::lock_guard lock(guard);
        view=session.View();
        if(view.stage==Stage::Ready && command==int(Command::None)) {
            monitoring=false;
            LOG_INFO("capture.idle skipped=%u",skipped.exchange(0));
        }
    }
    void Shutdown() {
        auto& projection=CaptureProjection::control;
        projection.buffer=0; projection.closeUp=false; projection.fit=false;
        LOG_INFO("capture.projection source=unload applied=%u rejected=%u",projection.applied.load(),projection.rejected.load());
        session.Shutdown(windows,Clock::now()); monitoring=false;
    }
    void Draw() {
        if(!ImGui::CollapsingHeader("Capture resolution")) return;
        panel=true;
        static ImHelpers::LayoutLog layout;
        layout.Observe("Features/CaptureResolution",ImGui::GetFontSize()*16);
        Status snapshot;
        Target t;
        bool busy;
        {
            std::lock_guard lock(guard);
            snapshot=view;t=last;busy=command!=int(Command::None);
        }
        const auto send=[this](int c,Size size={}) {
            std::lock_guard lock(guard);
            if(command==int(Command::None)) { requested=size; command=c;monitoring=true; }
        };
        ImGui::TextWrapped("%s",snapshot.message);
        const bool current = t.id && Clock::now()-t.observed <= std::chrono::milliseconds(1500);
        if(current) ImGui::TextWrapped("DXGI buffer  %d x %d",t.buffer.w,t.buffer.h);
        else ImGui::TextDisabled("Waiting for a fresh buffer");
        auto& lens=CaptureProjection::control;
        if (lens.supported) {
            bool fit=lens.fit,nearShot=lens.closeUp;
            const bool fitEdit=ImGui::Checkbox("Fit Freecam to current buffer",&fit);
            ImHelpers::Tooltip("Match the current DXGI aspect even without a resize. Game letterboxing may remain.");
            const bool nearEdit=ImGui::Checkbox("Close-up clipping (2 cm)",&nearShot);
            ImHelpers::Tooltip("Reduces near clipping. Character transparency and fade effects are separate.");
            if(fitEdit || nearEdit) {
                if(fitEdit) lens.buffer=0;
                lens.fit=fit; lens.closeUp=nearShot;
                LOG_INFO("capture.projection source=menu fit=%d near=%d applied=%u rejected=%u",fit,nearShot,
                    lens.applied.load(),lens.rejected.load());
            }
        }
        ImGui::BeginDisabled(busy);
        if(snapshot.stage==Stage::Ready) {
            static int index=2;
            constexpr const char* labels[]{"2560 x 1440","2944 x 1656","3840 x 2160  (4K)","7680 x 4320  (8K)","Custom / ultrawide"};
            static_assert(std::size(labels)==Custom+1);
            static bool allowLarge=false;
            static int dimensions[2]={3440,1440};
            ImGui::SetNextItemWidth(-1);
            if(ImGui::Combo("##CapturePreset",&index,labels,int(std::size(labels)))) allowLarge=false;
            if(index==Custom) {
                ImGui::TextUnformatted("Width and height");
                ImGui::SetNextItemWidth(-1);
                if (ImGui::InputInt2("##CaptureDimensions",dimensions)) allowLarge=false;
            }
            const auto size=index==Custom?Size{dimensions[0],dimensions[1]}:presets[index];
            if(!ValidSize(size)) ImGui::TextWrapped("640 x 360 to 8192 x 4320. Aspect 0.5 to 4. Maximum 8K pixel count.");
            else ImGui::TextWrapped("%.3f : 1   Try for 15 seconds. Large sizes may exceed GPU memory.",double(size.w)/size.h);
            if(Large(size)) ImGui::Checkbox("Allow above 4K this time",&allowLarge);
            ImGui::BeginDisabled(!current || !t.windowed || !ValidSize(size) || (Large(size) && !allowLarge));
            if(ImGui::Button("Try resolution")) {send(index,size);allowLarge=false;}
            ImGui::EndDisabled();
        } else {
            ImGui::Text("Window  %d x %d",snapshot.client.w,snapshot.client.h);
            if(snapshot.stage==Stage::Confirm) {
                auto seconds=std::chrono::duration<float>(snapshot.deadline-Clock::now()).count();
                ImGui::Text("Restoring in %.0f s",std::max(0.f,seconds));
                if(ImGui::Button("Keep size")) send(int(Command::Keep));
                if(ImGui::GetContentRegionAvail().x>ImGui::GetFontSize()*17) ImGui::SameLine();
            }
            if(snapshot.stage!=Stage::Restoring && ImGui::Button("Restore window"))
                send(int(Command::Restore));
        }
        ImGui::EndDisabled();
    }
};
inline Control control;
}
