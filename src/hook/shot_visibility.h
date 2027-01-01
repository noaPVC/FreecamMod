#pragma once
#include <cstdint>

namespace ShotVisibility {
// Optional, session-only cinematic controls. Pump runs on the existing mod worker.
void Attach(bool supportedBuild, uintptr_t image, uintptr_t worldSlot);
void Camera(bool enabled);
void Pump();
void Panel();
void Detach(bool processDetach);
}
