#include "dx12hook.h"
#ifdef FREECAM_DYNAMIC
#include "hook/scenery_draw.h"
#endif

#include "utils/debug.h"
#include <MinHook.h>
#include <mutex>

namespace DX12Hook {
    void* g_executeCommandLists{};
    void* g_present{};
    void* g_resizeBuffers{};
    
    using present_t = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT);
    using resize_buffers_t = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
    using execute_command_lists_t = void(__stdcall*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

    present_t g_origPresent{};
    resize_buffers_t  g_origResizeBuffers{};
    execute_command_lists_t g_origExecuteCommandLists{};
    
    namespace {
        HWND targetWindow{};
        ULONGLONG started{};
        bool reportedWait{};
        unsigned skipped{};
        std::mutex selection;
        std::atomic<IDXGISwapChain*> selectedChain{}; // Lifetime held by g_swap_chain.
        ComPtr<ID3D12CommandQueue> queueOwner;

        enum Skip : unsigned { Description = 1, OtherWindow = 2, Device = 4, Interface = 8,
                               OtherType = 16, OtherDevice = 32 };
        void SkipOnce(Skip bit, const char* reason, HRESULT hr = S_OK) {
            if (skipped & bit) return;
            skipped |= bit;
            LOG_INFO("ui.start source=dx12 outcome=skipped reason=%s hr=%lx elapsed_ms=%llu",
                reason, hr, GetTickCount64() - started);
        }
    }

    bool BindWindow(HWND gameWindow) {
        // ModUtils stores its HWND in a header-local static. The caller must pass
        // the very same window it used for input, before any hooks are enabled.
        if (!gameWindow || !IsWindow(gameWindow)) {
            LOG_ERROR("ui.start source=dx12 stage=window outcome=invalid");
            return false;
        }
        targetWindow = gameWindow;
        started = GetTickCount64();
        skipped = 0;
        reportedWait = false;
        LOG_INFO("ui.start source=dx12 stage=window outcome=bound");
        return true;
    }

    void CheckStartup() {
        if (!targetWindow || reportedWait || g_command_queue.load()) return;
        const auto elapsed = GetTickCount64() - started;
        if (elapsed < 5000) return;
        reportedWait = true;
        LOG_WARN("ui.start source=dx12 stage=%s outcome=waiting elapsed_ms=%llu",
            selectedChain.load() ? "queue" : "present", elapsed);
    }

    class DummyHWND {
        HWND hwnd{};
    public:
        DummyHWND() { hwnd = CreateWindowExW(0, L"STATIC", L"dummy", WS_POPUP, 0, 0, 1, 1, NULL, NULL, NULL, NULL); }
        DummyHWND(const DummyHWND&) = delete;
        ~DummyHWND() { DestroyWindow(hwnd); }
        operator HWND() const { return hwnd; }
        DummyHWND& operator=(const DummyHWND&) = delete;
    };
    
    inline bool IsFailed(HRESULT result, LPCWSTR error_msg) {
        if (FAILED(result)) {
            LOG_ERROR("%ls (HRESULT=0x%08X)", error_msg, (UINT)result);
            return true;
        }
        return false;
    }
    
    inline bool Hook(LPVOID pTarget, LPVOID pDetour, LPVOID* ppOriginal) {
        const MH_STATUS createStatus = MH_CreateHook(pTarget, pDetour, ppOriginal);
        if (createStatus != MH_OK) {
            LOG_ERROR("MH_CreateHook failed (status=%d, target=%p, detour=%p)", createStatus, pTarget, pDetour);
            return false;
        }

        const MH_STATUS enableStatus = MH_EnableHook(pTarget);
        if (enableStatus != MH_OK) {
            LOG_ERROR("MH_EnableHook failed (status=%d, target=%p)", enableStatus, pTarget);
            MH_RemoveHook(pTarget);
            return false;
        }

        LOG_INFO("Hook installed successfully: target=%p, original=%p", pTarget, ppOriginal ? *ppOriginal : nullptr);
        return true;
    }
    
    void ObservePresent(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags) {
        if ((flags & DXGI_PRESENT_TEST) || !targetWindow) return;
        if (!selectedChain.load()) {
            std::unique_lock lock(selection, std::try_to_lock);
            if (!lock || selectedChain.load()) return;
            DXGI_SWAP_CHAIN_DESC d{};
            auto hr = swapChain->GetDesc(&d);
            if (FAILED(hr)) return SkipOnce(Description, "description", hr);
            if (d.OutputWindow != targetWindow) return SkipOnce(OtherWindow, "other_window");
            ComPtr<ID3D12Device> device;
            hr = swapChain->GetDevice(IID_PPV_ARGS(&device));
            if (FAILED(hr)) return SkipOnce(Device, "device", hr);
            hr = swapChain->QueryInterface(IID_PPV_ARGS(&g_swap_chain));
            if (FAILED(hr)) return SkipOnce(Interface, "swapchain3", hr);
            g_device = std::move(device);
            selectedChain.store(swapChain);
            LOG_INFO("ui.start source=dx12 stage=present outcome=matched elapsed_ms=%llu", GetTickCount64() - started);
        }
        if (selectedChain.load() != swapChain || !g_command_queue.load()) return;
        if (g_presentCallback) g_presentCallback(swapChain, syncInterval, flags);
    }

    inline HRESULT __stdcall hkPresent(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags) {
        ObservePresent(swapChain, syncInterval, flags);
        return g_origPresent(swapChain, syncInterval, flags);
    }
    
    inline HRESULT __stdcall hkResizeBuffers(IDXGISwapChain* swapChain, UINT bufferCount, UINT width, UINT height, DXGI_FORMAT newFormat, UINT swapChainFlags) {
        if (swapChain != selectedChain.load())
            return g_origResizeBuffers(swapChain, bufferCount, width, height, newFormat, swapChainFlags);
        g_is_resizing = true;

        if (g_beforeResizeBuffersCallback)
            g_beforeResizeBuffersCallback(swapChain, bufferCount, width, height, newFormat, swapChainFlags);
    
        HRESULT hr = g_origResizeBuffers(swapChain, bufferCount, width, height, newFormat, swapChainFlags);
    
        if (g_afterResizeBuffersCallback)
            g_afterResizeBuffersCallback(swapChain, hr);
    
        g_is_resizing = false;

        return hr;
    }
    
    void ObserveQueue(ID3D12CommandQueue* commandQueue) {
        if (g_command_queue.load() || !selectedChain.load()) return;
        std::unique_lock lock(selection, std::try_to_lock);
        if (!lock || g_command_queue.load()) return;
        // Copy/compute submissions can arrive first on every frame. Wait for
        // the first eligible graphics queue without consuming that opportunity.
        if (commandQueue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT)
            return SkipOnce(OtherType, "non_graphics_queue");
        ComPtr<ID3D12Device> owner;
        const auto hr = commandQueue->GetDevice(IID_PPV_ARGS(&owner));
        if (FAILED(hr) || owner.Get() != g_device.Get()) return SkipOnce(OtherDevice, "other_device", hr);
        queueOwner = commandQueue;
        g_command_queue.store(commandQueue);
        LOG_INFO("ui.start source=dx12 stage=queue outcome=matched elapsed_ms=%llu", GetTickCount64() - started);
    }

    inline void __stdcall hkExecuteCommandLists(ID3D12CommandQueue* commandQueue, UINT numCommandLists, ID3D12CommandList* const* ppCommandLists) {
        ObserveQueue(commandQueue);
        if (g_executeCommandListsCallback) g_executeCommandListsCallback(commandQueue, numCommandLists, ppCommandLists);
        g_origExecuteCommandLists(commandQueue, numCommandLists, ppCommandLists);
    }
    
    inline ComPtr<ID3D12Device> CreateDummyDevice() {
        ComPtr<ID3D12Device> device{};
        HRESULT hr = D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device));
        if (IsFailed(hr, L"Failed CreateDummyDevice")) return nullptr;
        return device;
    }
    
    inline ComPtr<ID3D12CommandQueue> CreateDummyCommandQueue(ID3D12Device* device) {
        D3D12_COMMAND_QUEUE_DESC desc{};
        desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    
        ComPtr<ID3D12CommandQueue> commandQueue;
        HRESULT hr = device->CreateCommandQueue(&desc, IID_PPV_ARGS(&commandQueue));
        if (IsFailed(hr, L"Failed CreateCommandQueue")) return nullptr;
        return commandQueue;
    }
    
    inline ComPtr<IDXGISwapChain> CreateDummySwapChain(ID3D12CommandQueue* commandQueue) {
        ComPtr<IDXGIFactory4> factory{};
        HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        if (IsFailed(hr, L"Failed to CreateDXGIFactory1")) return nullptr;
    
        DummyHWND dummyWindow{};
        if (!dummyWindow) return nullptr;
    
        DXGI_SWAP_CHAIN_DESC swapChainDesc{};
        swapChainDesc.BufferCount = 2;
        swapChainDesc.BufferDesc.Width = 100;
        swapChainDesc.BufferDesc.Height = 100;
        swapChainDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        swapChainDesc.OutputWindow = dummyWindow;
        swapChainDesc.SampleDesc.Count = 1;
        swapChainDesc.Windowed = TRUE;
    
        ComPtr<IDXGISwapChain> swapChain{};
        hr = factory->CreateSwapChain(commandQueue, &swapChainDesc, &swapChain);
        if (IsFailed(hr, L"Failed to CreateSwapChain")) return nullptr;
        return swapChain;
    }

    bool Initialize(HWND gameWindow) {
        if (!BindWindow(gameWindow)) return false;
        LOG_INFO("Initializing DX12Hook...");
        ComPtr<ID3D12Device> device = CreateDummyDevice();
        if (!device) return false;
        LOG_INFO("Device = %p", device.Get());

        ComPtr<ID3D12CommandQueue> commandQueue = CreateDummyCommandQueue(device.Get());
        if (!commandQueue) return false;
        LOG_INFO("CommandQueue = %p", commandQueue.Get());

        void** commandQueueVTable = *reinterpret_cast<void***>(commandQueue.Get());
        g_executeCommandLists = commandQueueVTable[10];

        ComPtr<IDXGISwapChain> swapChain = CreateDummySwapChain(commandQueue.Get());
        if (!swapChain) return false;
        LOG_INFO("SwapChain = %p", swapChain.Get());

        void** swapChainVTable = *reinterpret_cast<void***>(swapChain.Get());
        g_present = swapChainVTable[8];
        g_resizeBuffers = swapChainVTable[13];
        LOG_INFO("Present = %p", g_present);
        LOG_INFO("ResizeBuffers = %p", g_resizeBuffers);

        if (!Hook(g_executeCommandLists, &hkExecuteCommandLists, (void**)&g_origExecuteCommandLists)) return false;
        if (!Hook(g_resizeBuffers, &hkResizeBuffers, (void**)&g_origResizeBuffers)) return false;
        if (!Hook(g_present, &hkPresent, (void**)&g_origPresent)) return false;
#ifdef FREECAM_DYNAMIC
        SceneryGate::Attach(device.Get());
#endif

        return true;
    }

    void Uninitialize() {
        LOG_INFO("Uninitializing DX12Hook...");
#ifdef FREECAM_DYNAMIC
        SceneryGate::Detach();
#endif
        if (g_origPresent) MH_RemoveHook(g_present);
        if (g_origResizeBuffers) MH_RemoveHook(g_resizeBuffers);
        if (g_origExecuteCommandLists) MH_RemoveHook(g_executeCommandLists);
        g_origPresent = nullptr;
        g_origResizeBuffers = nullptr;
        g_origExecuteCommandLists = nullptr;
        targetWindow = nullptr;
        g_command_queue = nullptr;
        queueOwner.Reset();
        selectedChain = nullptr;
        g_swap_chain.Reset();
        g_device.Reset();
    }
}
