#pragma once
#ifdef FREECAM_GRID
#include <cstdint>

namespace Fog {
void Attach(uintptr_t image);
void Detach();
void Camera(bool valid);
void Stop();
void Pump();
void Panel();
}
#endif
