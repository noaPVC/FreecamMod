#pragma once
#include "utils/windows_lean.h"
#include <dxgi1_6.h>

namespace Overlay {
// Only a live descriptor can tell us what survived ResizeBuffers, including
// failed calls and the zero / UNKNOWN "preserve existing" arguments.
inline bool UsableBuffers(const DXGI_SWAP_CHAIN_DESC1& d) {
    return d.Width && d.Height && d.BufferCount >= 2 && d.BufferCount <= DXGI_MAX_SWAP_CHAIN_BUFFERS &&
        d.Format != DXGI_FORMAT_UNKNOWN && d.SampleDesc.Count == 1;
}
inline bool UsableFrame(UINT index, UINT allocated, bool hasResource) {
    return hasResource && index < allocated;
}
}
