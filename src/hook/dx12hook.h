#pragma once
#include "utils/windows_lean.h"
#include <wrl.h>

#include <d3d12.h>
#include <dxgi1_6.h>

#include <functional>
#include <atomic>

using Microsoft::WRL::ComPtr;

namespace DX12Hook {
    // Published only after a direct queue from the selected device is retained.
    inline std::atomic<ID3D12CommandQueue*> g_command_queue{nullptr};
    inline ComPtr<ID3D12Device> g_device{};
    inline ComPtr<IDXGISwapChain3> g_swap_chain{};

    inline std::atomic<bool> g_is_resizing{false};

    using present_callback_t = std::function<void(IDXGISwapChain*, UINT, UINT)>;
    using resize_buffers_callback_t = std::function<void(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT)>;
    using execute_command_lists_callback_t = std::function<void(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*)>;

    inline present_callback_t g_presentCallback{};
    inline resize_buffers_callback_t g_beforeResizeBuffersCallback{};
    inline std::function<void(IDXGISwapChain*, HRESULT)> g_afterResizeBuffersCallback{};
    inline execute_command_lists_callback_t g_executeCommandListsCallback{};

    bool Initialize(HWND gameWindow);
    void CheckStartup();
    void Uninitialize();

    // Shared by the DXGI callbacks and the offline WARP fixture.
    bool BindWindow(HWND gameWindow);
    void ObservePresent(IDXGISwapChain* chain, UINT syncInterval, UINT flags);
    void ObserveQueue(ID3D12CommandQueue* queue);
}
