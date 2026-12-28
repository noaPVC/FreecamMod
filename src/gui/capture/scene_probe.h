#pragma once
#include "core/features/flight_trace.h"
#include "utils/debug.h"
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cmath>

namespace Overlay {
// Render thread only. No driver query, texture copy or allocation on the camera thread.
class LocalMemory {
    using Clock = FlightTrace::Clock;
    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
    unsigned id{};
    Clock::time_point sampled{};
    std::optional<Flight::Budget> budget;
    HRESULT last = S_FALSE;
    unsigned reports{};
public:
    std::optional<Flight::Budget> Observe(unsigned capture, IDXGISwapChain* chain, ID3D12Device* device,
                                          Clock::time_point now) {
        if (!capture) return {};
        if (id != capture) {
            id = capture;
            reports = 0;
            last = S_FALSE;
            sampled = {};
            budget.reset();
        }
        if (last == S_FALSE || now - sampled >= std::chrono::milliseconds(500)) {
            sampled = now;
            HRESULT hr = S_OK;
            if (!adapter) {
                Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
                hr = chain->GetParent(IID_PPV_ARGS(&factory));
                if (SUCCEEDED(hr)) hr = factory->EnumAdapterByLuid(device->GetAdapterLuid(), IID_PPV_ARGS(&adapter));
            }
            DXGI_QUERY_VIDEO_MEMORY_INFO info{};
            if (SUCCEEDED(hr)) hr = adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info);
            if (SUCCEEDED(hr) && !info.Budget) hr = E_FAIL;
            if (last != hr && reports++ < 4)
                Logger::Log(FAILED(hr) ? "WARN" : "INFO", "trace.budget source=dxgi id=%u available=%d hr=%lx",
                    id, SUCCEEDED(hr), hr);
            last = hr;
            if (SUCCEEDED(hr)) budget = Flight::Budget{info.CurrentUsage, info.Budget};
            else budget.reset();
        }
        if (budget) budget->ageMs = unsigned(std::chrono::duration_cast<std::chrono::milliseconds>(now - sampled).count());
        return budget;
    }
};

// Each swap-chain frame owns its own 16 KiB staging buffer. It is read only after
// the overlay's existing allocator fence, and released with that frame on resize.
class CenterProbe {
    using Clock = FlightTrace::Clock;
    static constexpr unsigned side = 64, pitch = side * 4, bytes = pitch * side;
    static_assert(pitch == D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
    Microsoft::WRL::ComPtr<ID3D12Resource> staging;
    Flight::Ticket pending{};
    DXGI_FORMAT format{};
    unsigned failedCapture{};

    static bool Supported(DXGI_FORMAT f) {
        return f == DXGI_FORMAT_R8G8B8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
               f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
               f == DXGI_FORMAT_R10G10B10A2_UNORM;
    }

    HRESULT Allocate(ID3D12Device* device) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width = bytes;
        buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = buffer.SampleDesc.Count = 1;
        buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        return device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&staging));
    }

    void Fail(FlightTrace& trace, Flight::Ticket ticket, const char* stage, HRESULT hr) {
        if (failedCapture != ticket.capture)
            LOG_WARN("trace.center source=dx12 id=%u stage=%s hr=%lx", ticket.capture, stage, hr);
        failedCapture = ticket.capture;
        trace.Complete(ticket, Flight::Probe::Failed);
    }
public:
    // Code-value statistics only. No transfer function, exposure or object inference.
    static Flight::Statistics Measure(const uint32_t* pixels, DXGI_FORMAT f) {
        const bool ten = f == DXGI_FORMAT_R10G10B10A2_UNORM;
        const bool bgr = f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        const unsigned bits = ten ? 10 : 8, mask = (1u << bits) - 1;
        double red{}, green{}, blue{}, sum{}, squared{}, edges{};
        double above[side]{};
        for (unsigned y = 0; y < side; ++y) {
            double left{};
            for (unsigned x = 0; x < side; ++x) {
                const auto p = pixels[y * side + x];
                const double r = ((p >> (bgr ? 16 : 0)) & mask) / double(mask);
                const double g = ((p >> bits) & mask) / double(mask);
                const double b = ((p >> (bgr ? 0 : bits * 2)) & mask) / double(mask);
                const double l = .2126 * r + .7152 * g + .0722 * b;
                red += r; green += g; blue += b;
                sum += l; squared += l * l;
                if (x) edges += std::abs(l - left);
                if (y) edges += std::abs(l - above[x]);
                above[x] = left = l;
            }
        }
        constexpr double count = side * side;
        const double mean = sum / count;
        return {float(red / count), float(green / count), float(blue / count), float(mean),
                float(std::sqrt(std::max(0., squared / count - mean * mean))), float(edges / (2 * side * (side - 1)))};
    }

    void Resolve(FlightTrace& trace) {
        if (!pending) {
            if (staging && !trace.IsCapturing()) staging.Reset();
            return;
        }
        auto ticket = pending;
        pending = {};
        if (ticket.capture != trace.CaptureId()) { staging.Reset(); return; }
        const auto began = Clock::now();
        void* data{};
        const D3D12_RANGE read{0, bytes}, written{0, 0};
        const HRESULT hr = staging->Map(0, &read, &data);
        if (FAILED(hr)) { Fail(trace, ticket, "map", hr); return; }
        const auto stats = Measure(static_cast<const uint32_t*>(data), format);
        staging->Unmap(0, &written);
        trace.Complete(ticket, Flight::Probe::Ready, stats,
            std::chrono::duration<double, std::micro>(Clock::now() - began).count());
    }

    void Enqueue(FlightTrace& trace, Flight::Ticket ticket, ID3D12Device* device,
                 ID3D12GraphicsCommandList* list, ID3D12Resource* target, const D3D12_RESOURCE_DESC& d) {
        if (!ticket) return;
        if (!Supported(d.Format) || d.Width < side || d.Height < side || d.SampleDesc.Count != 1 ||
            d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.DepthOrArraySize != 1 || d.MipLevels != 1) {
            trace.Complete(ticket, Flight::Probe::Unsupported);
            return;
        }
        if (failedCapture == ticket.capture) { trace.Complete(ticket, Flight::Probe::Failed); return; }
        if (!staging) {
            const HRESULT hr = Allocate(device);
            if (FAILED(hr)) { Fail(trace, ticket, "allocate", hr); return; }
        }
        const unsigned x = unsigned((d.Width - side) / 2), y = (d.Height - side) / 2;
        D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
        src.pResource = target;
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.pResource = staging.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint.Footprint = {d.Format, side, side, 1, pitch};
        const D3D12_BOX box{x, y, 0, x + side, y + side, 1};
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {target, 0, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1, &barrier);
        list->CopyTextureRegion(&dst, 0, 0, 0, &src, &box);
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        list->ResourceBarrier(1, &barrier);
        format = d.Format;
        pending = ticket;
    }
};
}
