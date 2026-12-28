#pragma once
#include "capture_size.h"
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
    std::atomic<bool> monitoring{false}, panel{false};
    uint64_t serial{};
    Stamp nextObserve{},nextPump{};
    std::atomic<unsigned> skipped{};
public:
    void Present(IDXGISwapChain* chain) {
        if(!chain || (!monitoring && !panel.exchange(false))) return;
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
    }
    void Pump() {
        if(!monitoring) return;
        const auto now=Clock::now();
        if(now<nextPump) return;
        nextPump=now+std::chrono::milliseconds(60);
        Target t;
        int cmd;
        {
            std::lock_guard lock(guard);
            t=last; cmd=command; command=int(Command::None);
        }
        session.Update(windows,t,now,cmd);
        std::lock_guard lock(guard);
        view=session.View();
        if(view.stage==Stage::Ready && command==int(Command::None)) {
            monitoring=false;
            LOG_INFO("capture.idle skipped=%u",skipped.exchange(0));
        }
    }
    void Shutdown() { session.Shutdown(windows,Clock::now());monitoring=false; }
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
        const auto send=[this](int c) {
            std::lock_guard lock(guard);
            if(command==int(Command::None)) { command=c;monitoring=true; }
        };
        ImGui::TextWrapped("%s",snapshot.message);
        const bool current = t.id && Clock::now()-t.observed <= std::chrono::milliseconds(1500);
        if(current) ImGui::TextWrapped("DXGI buffer  %d x %d",t.buffer.w,t.buffer.h);
        else ImGui::TextDisabled("Waiting for a fresh buffer");
        ImGui::BeginDisabled(busy);
        if(snapshot.stage==Stage::Ready) {
            static int index=2;
            constexpr const char* labels[]{"2560 x 1440","2944 x 1656","3840 x 2160  (4K)","7680 x 4320  (8K)"};
            ImGui::SetNextItemWidth(-1);
            ImGui::Combo("##CapturePreset",&index,labels,4);
            ImGui::TextWrapped("Try for 15 seconds. Larger sizes can exceed your GPU memory.");
            static bool accept8k=false;
            if(index==3) ImGui::Checkbox("Allow 8K for this attempt",&accept8k);
            ImGui::BeginDisabled(!current || !t.windowed || (index==3 && !accept8k));
            if(ImGui::Button("Try resolution")) {send(index);accept8k=false;}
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
