#include "freecam.h"
#include "hook/dx12hook.h"
#include "gui/overlay.h"
#include "build_info.h"
#include "imgui_internal.h"
#ifdef FREECAM_DYNAMIC
#include "gui/scenery_panel.h"
#endif
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

struct TestWindow {
    HWND hwnd = CreateWindowExW(0, L"STATIC", L"Freecam test", WS_POPUP,
        0, 0, 1280, 720, nullptr, nullptr, nullptr, nullptr);
    ~TestWindow() { if (hwnd) DestroyWindow(hwnd); }
};

struct Menu {
    FreeCamera camera;
    Config cfg;
    Input input;
    ActionManager actions{input};
    HookManager hooks;
    Speedhack speed;
    Timeline timeline{camera};
    ModContext context{camera, cfg, input, actions, hooks, speed, timeline};
    GUI gui{context};
};

void Run(const char* config) {
    namespace fs = std::filesystem;
    TestWindow game, other;
    CHECK(game.hwnd && other.hwnd);
    ModUtils::muWindow = game.hwnd; // Only the test translation unit can see this copy.
    auto menu = std::make_unique<Menu>();
    CHECK(menu->cfg.Initialize(GetModuleHandleW(nullptr), menu->actions));
    fs::copy_file(config, menu->cfg.GetConfigDirPath() / "config.ini", fs::copy_options::overwrite_existing);
    menu->cfg.Reload();
    menu->input.SetWindowFocused(true);
    // A complete key tap can arrive between two camera updates. The
    // normal end-of-Present reset must not eat it or double-fire it.
    auto cameraTap=[&] {
        menu->input.UpdateKey(VK_F1,true);
        menu->input.UpdateKey(VK_F1,true,true);
        menu->input.UpdateKey(VK_F1,false);
        menu->input.Reset();
    };
    cameraTap();
    CHECK(menu->input.TakeCameraToggles()==1);
    CHECK(!menu->input.TakeCameraToggles());
    cameraTap();
    cameraTap();
    CHECK(menu->input.TakeCameraToggles()==2);
    cameraTap();
    CHECK(!menu->input.TakeCameraToggles(GetTickCount64()+751));
    cameraTap();
    menu->input.SetWindowFocused(false);
    menu->input.SetWindowFocused(true);
    CHECK(!menu->input.TakeCameraToggles());
    menu->input.SetEditing(true);
    cameraTap();
    menu->input.SetEditing(false);
    CHECK(!menu->input.TakeCameraToggles());
    menu->input.SetCameraEnabled(true);
    cameraTap();
    CHECK(menu->input.TakeCameraToggles()==1);
    cameraTap();
    menu->input.SetCameraEnabled(false);
    CHECK(!menu->input.TakeCameraToggles());
    cameraTap();
    menu->actions.BindAction({ActionType::Toggle,{VK_CONTROL,VK_F1}});
    menu->actions.PublishCommands(nullptr,nullptr,nullptr);
    CHECK(!menu->input.TakeCameraToggles());
    cameraTap();
    CHECK(!menu->input.TakeCameraToggles());
    menu->input.UpdateKey(VK_CONTROL,true);
    cameraTap();
    menu->input.UpdateKey(VK_CONTROL,false);
    CHECK(menu->input.TakeCameraToggles()==1);
    menu->cfg.Reload();
    int initialized = 0, frames = 0;
    bool plain=false,notice=false;
    Overlay::SetImGuiInitCallback([&] {
        ++initialized;
        menu->gui.Initialize();
        ImGui::GetIO().IniFilename = nullptr;
    });
    Overlay::SetRenderCallback([&] {
        ++frames;
        menu->gui.Render();
        if (notice)
            ImGui::GetForegroundDrawList()->AddRectFilled({8,8},{60,18},IM_COL32_WHITE);
        if (plain) return;
#ifdef FREECAM_DYNAMIC
        // Exercise the real panel in a narrow hidden window without touching a game.
        ImGui::SetNextWindowSize(ImVec2(252, 390));
        ImGui::Begin("Scenery fixture");
        SceneryGate::gate.ready = frames > 1;
        ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        SceneryGate::Panel();
        ImGui::End();
#endif
    });
    Overlay::InitializeOverlay(menu->camera.GetFlightTrace());

    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<ID3D12Device> device;
    CHECK(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))));
    CHECK(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter))));
    CHECK(SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))));
    auto makeQueue = [&](D3D12_COMMAND_LIST_TYPE type) {
        D3D12_COMMAND_QUEUE_DESC desc{};
        desc.Type = type;
        ComPtr<ID3D12CommandQueue> queue;
        CHECK(SUCCEEDED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue))));
        return queue;
    };
    auto direct = makeQueue(D3D12_COMMAND_LIST_TYPE_DIRECT);
    auto copy = makeQueue(D3D12_COMMAND_LIST_TYPE_COPY);
    auto makeChain = [&](HWND hwnd) {
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Width = 1280;
        d.Height = 720;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.SampleDesc.Count = 1;
        d.BufferCount = 2;
        d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        ComPtr<IDXGISwapChain1> chain;
        CHECK(SUCCEEDED(factory->CreateSwapChainForHwnd(direct.Get(), hwnd, &d, nullptr, nullptr, &chain)));
        return chain;
    };
    auto valid = makeChain(game.hwnd), unrelated = makeChain(other.hwnd);
    using namespace DX12Hook;
    CHECK(!BindWindow(nullptr));
    CHECK(BindWindow(ModUtils::muWindow));
    auto draw = [&] { ObservePresent(valid.Get(), 0, 0); };
    ObservePresent(valid.Get(), 0, DXGI_PRESENT_TEST);
    for (unsigned i = 0; i < 500; ++i) ObservePresent(unrelated.Get(), 0, 0);
    ObserveQueue(direct.Get());
    CHECK(!g_swap_chain && !g_command_queue.load());
    draw();
    CHECK(g_swap_chain && !Overlay::IsInitialized());
    for (unsigned i = 0; i < 500; ++i) ObserveQueue(copy.Get());
    CHECK(!g_command_queue.load());
    ObserveQueue(direct.Get());
    CHECK(g_command_queue.load() == direct.Get());
    ObservePresent(unrelated.Get(), 0, 0);
    CHECK(frames == 0);
    draw();
    CHECK(Overlay::IsInitialized() && initialized == 1 && frames == 1);
    auto visible = [] {
        auto* window = ImGui::FindWindowByName(("Freecam " + std::string(MOD_VERSION)).c_str());
        return window && window->Active && !window->Hidden && window->DrawList->VtxBuffer.Size > 0;
    };
    draw();
    CHECK(visible());
    auto tap = [&] {
        menu->input.UpdateKey(VK_END, true);
        menu->input.UpdateKey(VK_END, true, true);
        menu->input.UpdateKey(VK_END, false);
    };
    tap();
    menu->input.Reset();
    draw();
    CHECK(!visible());
    // Simulate a clean recording. Even with no UI, sampling must submit
    // the copy and retire it on the next visit to this swap-chain slot.
    plain=true;
    const auto before=frames;
    for (int i=0;i<180;++i) {
        draw();
        CHECK(ImGui::GetDrawData()->CmdListsCount==0);
    }
    CHECK(frames==before+180 && !visible());
    auto& trace=menu->camera.GetFlightTrace();
    CHECK(trace.Start(true));
    trace.Record(nullptr,nullptr,{});
    draw();
    draw();
    CHECK(trace.GetSnapshot().last.render.probe==Flight::Probe::Ready);
    trace.Stop();
    // A notice can be the only overlay content while the menu stays closed.
    notice=true;
    draw();
    CHECK(!visible() && ImGui::GetDrawData()->CmdListsCount>0);
    notice=false;
    plain=false;
    tap();
    draw();
    CHECK(visible());
    tap();
    tap();
    draw();
    CHECK(visible());
    tap();
    menu->input.SetWindowFocused(false);
    menu->input.SetWindowFocused(true);
    draw();
    CHECK(visible());

    g_beforeResizeBuffersCallback(valid.Get(), 3, 960, 540, DXGI_FORMAT_UNKNOWN, 0);
    CHECK(!Overlay::IsInitialized());
    auto hr = valid->ResizeBuffers(3, 960, 540, DXGI_FORMAT_UNKNOWN, 0);
    g_afterResizeBuffersCallback(valid.Get(), hr);
    CHECK(SUCCEEDED(hr));
    draw();
    CHECK(Overlay::IsInitialized() && initialized == 1 && visible());
    Overlay::UninitializeOverlay();
    Uninitialize();
    CHECK(!g_swap_chain && !g_command_queue.load() && !Overlay::IsInitialized());
    Logger::Drain();
    auto lines = Logger::GetLogLines();
    auto occurrences = [&](const char* marker) {
        return std::count_if(lines.begin(), lines.end(), [&](const auto& line) {
            return line.find(marker) != std::string::npos;
        });
    };
    for (auto event : {"stage=window outcome=bound", "reason=other_window", "reason=non_graphics_queue",
                       "stage=present outcome=matched", "stage=queue outcome=matched", "ui.menu source=startup visible=1",
                       "ui.menu source=shortcut visible=0 taps=1", "ui.menu source=shortcut visible=1 taps=1",
                       "ui.menu source=shortcut visible=1 taps=2", "ui.menu source=focus outcome=discarded taps=1"})
        if (occurrences(event) != 1) throw std::runtime_error(event);
    CHECK(occurrences("overlay.frame source=dx12 outcome=submitted") == 2);
    CHECK(occurrences("overlay.work source=first_idle")>=1);
    const auto retired=std::find_if(lines.begin(),lines.end(),[](const auto& line) {
        return line.find("overlay.work source=retire")!=std::string::npos;
    });
    CHECK(retired!=lines.end());
    const auto value=[&](const std::string& field) {
        const auto pos=retired->find(field);
        CHECK(pos!=std::string::npos);
        return std::stoull(retired->substr(pos+field.size()));
    };
    CHECK(value(" empty=")>=180 && value(" probe_only=")==1);
    CHECK(value(" frames=")==value(" empty=")+value(" ui=")+value(" probe_only="));
    std::cout << *retired << '\n';
    for (auto reason:{"expired","focus_lost","camera_changed","rebind"})
        CHECK(occurrences((std::string("camera.toggle source=key outcome=discarded reason=")+reason).c_str())>=1);
    CHECK(occurrences("camera.toggle source=key outcome=ignored reason=editing")==1);
    CHECK(occurrences("Menu/Navigation") > 0);
#ifdef FREECAM_DYNAMIC
    CHECK(occurrences("panel=Features/CameraScenery") > 0);
#endif
    CHECK(occurrences("overlay.frame outcome=skipped") == 0);
}
}

int main(int argc, char** argv) {
    try {
        CHECK(argc == 2);
        Run(argv[1]);
        Logger::Shutdown();
        return 0;
    } catch (const std::exception& e) {
        Logger::Shutdown();
        std::cerr << "overlay-startup failed at " << e.what() << '\n';
        return 1;
    }
}
