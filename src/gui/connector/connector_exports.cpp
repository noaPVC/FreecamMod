#ifdef FREECAM_IGCS
#include "connector_link.h"
extern "C" __declspec(dllexport) int IGCS_StartScreenshotSession(uint8_t kind) {
    return CameraLink::session.Start(kind);
}
extern "C" __declspec(dllexport) void IGCS_EndScreenshotSession() {
    CameraLink::session.End();
}
extern "C" __declspec(dllexport) void IGCS_MoveCameraPanorama(float angle) {
    CameraLink::session.Panorama(angle);
}
extern "C" __declspec(dllexport) void IGCS_MoveCameraMultishot(float x,float y,float deg,bool fromStart) {
    CameraLink::session.Multi(x,y,deg,fromStart);
}
#endif
