// Standalone test double. No game, ReShade or graphics API required.
#include <cstdint>
#include <initializer_list>
#include <windows.h>
static BYTE bytes[8192];
static bool ready=false;
extern "C" __declspec(dllexport) bool connectFromCameraTools(){
    const HMODULE host=GetModuleHandleW(nullptr);
    for(const char* exportName : {"IGCS_StartScreenshotSession","IGCS_EndScreenshotSession",
        "IGCS_MoveCameraPanorama","IGCS_MoveCameraMultishot"})
        if(!GetProcAddress(host,exportName)) return false;
    ready=true;
    bytes[84]=83;
    return true;
}
extern "C" __declspec(dllexport) BYTE* getDataFromCameraToolsBuffer(){return ready?bytes:nullptr;}
// Partial path API. Any accidental call changes the ABI canary.
extern "C" __declspec(dllexport) void appendStateSnapshotToPath(int){bytes[84]=0;}
extern "C" __declspec(dllexport) void setReshadeStateInterpolated(int,int,int,float){bytes[84]=0;}
