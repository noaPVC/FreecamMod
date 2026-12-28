#pragma once
#ifdef FREECAM_GRID
#include "core/features/flight_observation.h"
namespace Grid {
void Attach();
void Detach();
void Sample(const Flight::Observation& s);
void Stop();
void Pump();
void Panel();
}
#endif
