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
// Test-only counters live after the ABI canary, well outside the frame.
extern "C" __declspec(dllexport) void addCameraPath(){++bytes[85];}
extern "C" __declspec(dllexport) void appendStateSnapshotToPath(int path){
    if (path!=0) bytes[84]=0;
    ++bytes[86];
}
extern "C" __declspec(dllexport) void setReshadeState(int path,int index){
    if (path!=0 || index<0 || index>=bytes[86]) bytes[84]=0;
    ++bytes[87]; bytes[88]=BYTE(index);
}
extern "C" __declspec(dllexport) void setReshadeStateInterpolated(int path,int from,int to,float blend){
    if (path!=0 || from<0 || to<0 || from>=bytes[86] || to>=bytes[86] || !(blend>=0 && blend<=1)) bytes[84]=0;
    ++bytes[89]; bytes[90]=BYTE(from); bytes[91]=BYTE(to); bytes[92]=BYTE(blend*100);
}
