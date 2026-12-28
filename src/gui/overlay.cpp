#include "gui/overlay.h"
#ifdef FREECAM_DYNAMIC
#include "core/features/resource_budget.h"
#endif
#include "gui/capture/buffers.h"
#include "gui/capture/scene_probe.h"
#include "gui/capture/capture_panel.h"
#ifdef FREECAM_IGCS
#include "gui/connector/connector_link.h"
#endif

#include "core/input/input.h"
#include "utils/debug.h"
#include "hook/dx12hook.h"

#include "utils/windows_lean.h"
#include <wrl.h>
#include <d3d12.h>
#include <dxgi1_6.h>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx12.h"

using Microsoft::WRL::ComPtr;

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
namespace Overlay {
    struct FrameContext {
        ComPtr<ID3D12CommandAllocator> command_allocator{};
        ComPtr<ID3D12Resource> render_target{};
        D3D12_CPU_DESCRIPTOR_HANDLE  render_target_descriptor{};
        UINT64 fence_value = 0;
        UINT64 ui_fence = 0;
        CenterProbe center;
    };

    render_callback_t g_render_callback{};
    imgui_init_callback_t g_imgui_init_callback{};
    std::atomic<bool> g_is_initialized{false};
    bool g_context = false;
    std::mutex g_renderMutex;
    FlightTrace* g_trace{};
    LocalMemory g_memory;

    HWND g_hwnd{};
    UINT g_buffer_count{};
    DXGI_FORMAT g_rtv_format{};

    FrameContext* g_frame_contexts{};

    ComPtr<ID3D12GraphicsCommandList> g_command_list{};
    ComPtr<ID3D12DescriptorHeap> g_rtv_heap{};
    ComPtr<ID3D12DescriptorHeap> g_srv_heap{};
    ComPtr<ID3D12Fence> g_fence{};
    HANDLE g_fence_event{};
    UINT64 g_fence_last_signaled = 0;

    // Only OnPresent and teardown access these under the render mutex.
    struct Work {
        UINT64 frames{}, empty{}, ui{}, probes{}, waits{}, waitUs{}, peakUs{};
        UINT uiIndex{};
        void Report(const char* source) const {
            LOG_INFO("overlay.work source=%s frames=%llu empty=%llu ui=%llu probe_only=%llu waits=%llu wait_us=%llu max_wait_us=%llu",
                source,frames,empty,ui,probes,waits,waitUs,peakUs);
        }
    } work;

    UINT g_attempts_to_init = 0;
    UINT max_attempts_to_init = 10;

    bool IsInitialized() { return g_is_initialized; }
    void SetRenderCallback(render_callback_t callback) { g_render_callback = std::move(callback); }
    void SetImGuiInitCallback(imgui_init_callback_t callback) { g_imgui_init_callback = std::move(callback); }

    bool WaitForFence(UINT64 value) {
        if (g_fence->GetCompletedValue() >= value) return true;
        const auto start=FlightTrace::Clock::now();
        if (FAILED(g_fence->SetEventOnCompletion(value, g_fence_event))) return false;
        const auto result=WaitForSingleObject(g_fence_event, 2000);
        const auto us=UINT64(std::chrono::duration_cast<std::chrono::microseconds>(FlightTrace::Clock::now()-start).count());
        ++work.waits;
        work.waitUs+=us;
        if (us>work.peakUs) work.peakUs=us;
        return result==WAIT_OBJECT_0 && g_fence->GetCompletedValue()>=value;
    }

    bool WaitForGPU() {
        return SUCCEEDED(DX12Hook::g_command_queue.load()->Signal(g_fence.Get(), ++g_fence_last_signaled)) &&
            WaitForFence(g_fence_last_signaled);
    }

    bool CreateRenderTargets() {
        for (UINT i = 0; i < g_buffer_count; ++i) {
            auto& frame = g_frame_contexts[i];
            const HRESULT result = DX12Hook::g_swap_chain->GetBuffer(i, IID_PPV_ARGS(&frame.render_target));
            if (FAILED(result) || !frame.render_target) {
                LOG_ERROR("overlay.buffers outcome=failed stage=get_buffer index=%u hr=%lx", i, result);
                return false;
            }
            DX12Hook::g_device->CreateRenderTargetView(frame.render_target.Get(), nullptr, frame.render_target_descriptor);
        }
        return true;
    }

    void Cleanup() {
        LOG_INFO("Cleaning up overlay...");
        if (work.frames) work.Report("retire");
        work={};
        g_memory = {};
        delete[] g_frame_contexts;
        g_frame_contexts = nullptr;
        g_buffer_count = 0;
        g_fence_last_signaled = 0;
        g_command_list.Reset();
        g_rtv_heap.Reset();
        g_srv_heap.Reset();
        g_fence.Reset();
        if (g_fence_event) { CloseHandle(g_fence_event); g_fence_event = nullptr; }
    }

    void ShutdownImGui() {
        ImGui_ImplDX12_Shutdown();
        ImGui_ImplWin32_Shutdown();
    }

    bool InitializeImGuiBackend(HWND hwnd) {
        if (!ImGui_ImplWin32_Init(hwnd)) return false;
        if (!ImGui_ImplDX12_Init(DX12Hook::g_device.Get(), g_buffer_count, g_rtv_format, g_srv_heap.Get(),
                g_srv_heap->GetCPUDescriptorHandleForHeapStart(), g_srv_heap->GetGPUDescriptorHandleForHeapStart())) {
            ImGui_ImplWin32_Shutdown();
            return false;
        }
        if (ImGui_ImplDX12_CreateDeviceObjects()) return true;
        ShutdownImGui();
        return false;
    }

    void InitializeImGui() {
        LOG_INFO("Initializing ImGui...");
        ImGui_ImplWin32_EnableDpiAwareness();

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();

        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

        ImGui::StyleColorsDark();

        if (g_imgui_init_callback)
            g_imgui_init_callback();

        io.Fonts->Build();
        g_context = true;
    }

    bool Initialize() {
        LOG_INFO("Initializing overlay... Attempt: %d", g_attempts_to_init);

        DXGI_SWAP_CHAIN_DESC1 swap_chain_desc1{};
        if (FAILED(DX12Hook::g_swap_chain->GetDesc1(&swap_chain_desc1))) {
            LOG_ERROR("Failed to get swapchain description");
            return false;
        }
        if (!UsableBuffers(swap_chain_desc1)) {
            LOG_WARN("overlay.buffers outcome=invalid count=%u format=%u width=%u height=%u", swap_chain_desc1.BufferCount,
                swap_chain_desc1.Format, swap_chain_desc1.Width, swap_chain_desc1.Height);
            return false;
        }
        g_buffer_count = swap_chain_desc1.BufferCount;
        g_rtv_format = swap_chain_desc1.Format;
        if (FAILED(DX12Hook::g_swap_chain->GetHwnd(&g_hwnd))) {
            LOG_ERROR("Failed to GetHwnd");
            return false;
        }

        g_frame_contexts = new FrameContext[g_buffer_count]{};

        {
            D3D12_DESCRIPTOR_HEAP_DESC desc{};
            desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            desc.NumDescriptors = g_buffer_count;
            desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            desc.NodeMask = 1;
            if (FAILED(DX12Hook::g_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&g_rtv_heap)))) {
                LOG_ERROR("Failed to create RTV descriptor heap");
                return false;
            }

            SIZE_T increment = DX12Hook::g_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            D3D12_CPU_DESCRIPTOR_HANDLE handle = g_rtv_heap->GetCPUDescriptorHandleForHeapStart();
            for (UINT i = 0; i < g_buffer_count; i++) {
                g_frame_contexts[i].render_target_descriptor = handle;
                handle.ptr += increment;
            }
        }

        {
            D3D12_DESCRIPTOR_HEAP_DESC desc{};
            desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            desc.NumDescriptors = 64;
            desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            desc.NodeMask = 1;
            if (FAILED(DX12Hook::g_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&g_srv_heap)))) {
                LOG_ERROR("Failed to create SRV heap");
                return false;
            }
        }

        for (UINT i = 0; i < g_buffer_count; ++i) {
            if (FAILED(DX12Hook::g_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_frame_contexts[i].command_allocator)))) {
                LOG_ERROR("Failed to CreateCommandAllocator[%u]", i);
                return false;
            }
        }

        if (FAILED(DX12Hook::g_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_frame_contexts[0].command_allocator.Get(), nullptr, IID_PPV_ARGS(&g_command_list)))) {
            LOG_ERROR("Failed to CreateCommandList");
            return false;
        }

        if (FAILED(g_command_list->Close())) {
            LOG_ERROR("Failed to close command list");
            return false;
        }

        if (FAILED(DX12Hook::g_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)))) {
            LOG_ERROR("Failed to create fence");
            return false;
        }

        g_fence_event = CreateEvent(nullptr, FALSE, FALSE, nullptr);
        if (!g_fence_event) {
            LOG_ERROR("Failed to CreateEvent");
            return false;
        }

        if (!CreateRenderTargets()) return false;
        if (!g_context) InitializeImGui();
        if (!InitializeImGuiBackend(g_hwnd)) {
            LOG_ERROR("overlay.buffers outcome=failed stage=backend");
            return false;
        }
        g_is_initialized = true;
        LOG_INFO("overlay.buffers outcome=ready count=%u format=%u width=%u height=%u",
            g_buffer_count, g_rtv_format, swap_chain_desc1.Width, swap_chain_desc1.Height);
        return true;
    }

    bool Render(Flight::LinkState link) {
        UINT back_buffer_idx = DX12Hook::g_swap_chain->GetCurrentBackBufferIndex();
        if (!UsableFrame(back_buffer_idx, g_buffer_count, back_buffer_idx < g_buffer_count &&
                g_frame_contexts[back_buffer_idx].render_target.Get())) return false;
        FrameContext* frame_context = &g_frame_contexts[back_buffer_idx];
        const auto complete=frame_context->fence_value;
        if (complete && !WaitForFence(complete)) return false;
        frame_context->fence_value=0;
        Flight::Ticket ticket{};
        D3D12_RESOURCE_DESC desc{};
        // Pair the latest camera update with this Present before drawing Freecam's UI.
        // A stopped or restarted capture cannot accept a delayed measurement.
        frame_context->center.Resolve(*g_trace);
        const auto id = g_trace->CaptureId();
        auto observer = id;
#ifdef FREECAM_DYNAMIC
        if (!observer && SceneryBudget::control.enabled) observer = ~0u;
#endif
        if (observer) {
            const auto now = FlightTrace::Clock::now();
            const auto budget = g_memory.Observe(observer, DX12Hook::g_swap_chain.Get(), DX12Hook::g_device.Get(), now);
#ifdef FREECAM_DYNAMIC
            SceneryBudget::control.Observe(SceneryBudget::Now(),budget);
#endif
            if (id) {
                desc = frame_context->render_target->GetDesc();
                ticket = g_trace->Present(id, {unsigned(desc.Width), desc.Height, unsigned(desc.Format), budget, link}, now);
            }
        }
        ImGui_ImplDX12_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        if (g_render_callback) g_render_callback();

        ImGui::Render();

        // Run input, notifications, trace pairing and connector work even
        // during a clean recording. Only omit an empty GPU submission.
        auto* data=ImGui::GetDrawData();
        bool draw=data->CmdListsCount!=0;
        if (!draw && data->Textures) {
            for (const auto* texture:*data->Textures)
                if (texture->Status!=ImTextureStatus_OK) { draw=true; break; }
        }
        draw=draw && data->DisplaySize.x>0 && data->DisplaySize.y>0;
        ++work.frames;
        if (!draw && !ticket) {
            if (++work.empty==1) work.Report("first_idle");
            return true;
        }

        // ImGui advances its upload ring only on RenderDrawData. Hidden
        // frames and probe-only copies decouple that ring from DXGI indices.
        auto& slot=g_frame_contexts[work.uiIndex%g_buffer_count];
        if ((draw && slot.ui_fence>complete && !WaitForFence(slot.ui_fence)) ||
            FAILED(frame_context->command_allocator->Reset()) ||
            FAILED(g_command_list->Reset(frame_context->command_allocator.Get(), nullptr))) return false;
        if (ticket)
            frame_context->center.Enqueue(*g_trace,ticket,DX12Hook::g_device.Get(),g_command_list.Get(),
                frame_context->render_target.Get(),desc);
        if (draw) {
            D3D12_RESOURCE_BARRIER barrier = {};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
            barrier.Transition.pResource = frame_context->render_target.Get();
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;

            ID3D12DescriptorHeap* heaps[] = { g_srv_heap.Get() };
            g_command_list->ResourceBarrier(1, &barrier);
            g_command_list->OMSetRenderTargets(1, &frame_context->render_target_descriptor, FALSE, nullptr);
            g_command_list->SetDescriptorHeaps(1, heaps);

            ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_command_list.Get());

            barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
            g_command_list->ResourceBarrier(1, &barrier);
        }
        if (FAILED(g_command_list->Close())) return false;

        ID3D12CommandList* lists[] = { g_command_list.Get() };
        auto* queue = DX12Hook::g_command_queue.load();
        queue->ExecuteCommandLists(1, lists);
        if (FAILED(queue->Signal(g_fence.Get(), ++g_fence_last_signaled))) return false;
        frame_context->fence_value = g_fence_last_signaled;
        if (draw) {
            slot.ui_fence=g_fence_last_signaled;
            ++work.uiIndex;
            ++work.ui;
        } else ++work.probes;
        if (g_fence_last_signaled==1)
            LOG_INFO("overlay.frame source=dx12 outcome=submitted vertices=%d",data->TotalVtxCount);
        return true;
    }


    bool RetireFrames() {
        if (g_is_initialized) {
            if (!WaitForGPU()) {
                LOG_ERROR("overlay.buffers outcome=deferred stage=fence");
                return false; // Keep resources alive until the GPU releases them.
            }
            g_is_initialized = false;
            ShutdownImGui();
        }
        Cleanup();
        return true;
    }

    bool g_retirePending = false;
    void OnPresent(IDXGISwapChain* swapChain, UINT, UINT flags) {
        std::unique_lock lock(g_renderMutex, std::try_to_lock);
        if (!lock || DX12Hook::g_is_resizing || (flags & DXGI_PRESENT_TEST) ||
            !DX12Hook::g_swap_chain || !DX12Hook::g_device || !DX12Hook::g_command_queue.load()) return;
        if (g_retirePending) {
            if (g_attempts_to_init >= max_attempts_to_init) return;
            if (!RetireFrames()) { ++g_attempts_to_init; return; }
            g_retirePending = false;
        }
        if (!g_is_initialized && g_attempts_to_init < max_attempts_to_init && !Initialize()) {
            Cleanup();
            ++g_attempts_to_init;
        }
        if (!g_is_initialized) return;
        CaptureSize::control.Present(swapChain);
        Flight::LinkState link{};
#ifdef FREECAM_IGCS
        link = CameraLink::link.Present();
#endif
        if (!Render(link)) {
            LOG_ERROR("overlay.frame outcome=skipped stage=render");
            g_retirePending = true;
            ++g_attempts_to_init;
        } else {
            if (work.frames%600==0) work.Report("periodic");
            g_attempts_to_init = 0;
        }
        if (auto* input = Input::GetInstance()) input->Reset();
    }

    void BeforeResizeBuffers(IDXGISwapChain*, UINT count, UINT width, UINT height, DXGI_FORMAT format, UINT) {
        std::unique_lock lock(g_renderMutex, std::try_to_lock);
        if (!lock) {
            LOG_WARN("overlay.resize stage=begin outcome=busy action=retain_resources");
            return;
        }
        LOG_INFO("overlay.resize source=dxgi stage=begin width=%u height=%u count=%u format=%u", width, height, count, format);
        g_retirePending = !RetireFrames();
        g_attempts_to_init = 0;
    }

    void AfterResizeBuffers(IDXGISwapChain*, HRESULT hr) {
        // Recreate from GetDesc1 on the next real Present, even after failure. The
        // old array, RTV heap, allocators and backend all depended on buffer count.
        Logger::Log(FAILED(hr) ? "WARN" : "INFO",
            "overlay.resize source=dxgi stage=return hr=%lx action=query_on_present", hr);
    }

    void OnExecuteCommandLists(ID3D12CommandQueue* commandQueue, UINT numCommandLists, ID3D12CommandList* const* ppCommandLists) {}

    void InitializeOverlay(FlightTrace& trace) {
        g_trace = &trace;
        DX12Hook::g_presentCallback = OnPresent;
        DX12Hook::g_beforeResizeBuffersCallback = BeforeResizeBuffers;
        DX12Hook::g_afterResizeBuffersCallback = AfterResizeBuffers;
        DX12Hook::g_executeCommandListsCallback = OnExecuteCommandLists;
    }

    void UninitializeOverlay(bool processDetach) {
        LOG_INFO("Uninitializing overlay...");

        DX12Hook::g_presentCallback = nullptr;
        DX12Hook::g_beforeResizeBuffersCallback = nullptr;
        DX12Hook::g_afterResizeBuffersCallback = nullptr;
        DX12Hook::g_executeCommandListsCallback = nullptr;

        if (processDetach) return; // Never wait on render or GPU work under loader lock.
        std::lock_guard lock(g_renderMutex);
        if (!RetireFrames()) return;
        if (g_context) {
            ImGui::DestroyContext();
            g_context = false;
        }
    }
}
