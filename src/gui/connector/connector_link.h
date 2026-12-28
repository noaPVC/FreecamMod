#pragma once
#include "connector_session.h"
#include "core/features/scene_sample.h"
#include "gui/helpers.h"
#include <cstring>

namespace CameraLink {
inline Session session;

// Discover the published IGCS Connector 2.7 path API without invoking any method.
inline constexpr const char* effectExports[] = {
    "addCameraPath", "removeCameraPath", "clearPaths", "appendStateSnapshotToPath",
    "insertStateSnapshotBeforeSnapshotOnPath", "appendStateSnapshotAfterSnapshotOnPath",
    "updateStateSnapshotOnPath", "removeStateSnapshotFromPath", "setReshadeState", "setReshadeStateInterpolated"
};
inline unsigned EffectCapabilities(HMODULE module) {
    unsigned mask = 0;
    for (unsigned i = 0; i < std::size(effectExports); ++i)
        if (GetProcAddress(module, effectExports[i])) mask |= 1u << i;
    return mask;
}

class Link {
    using Connect = bool(*)();
    using Buffer = BYTE*(*)();
    Buffer get=nullptr;
    BYTE* destination=nullptr;
    HMODULE addon=nullptr;
    unsigned mask=0;
    const char* status="Requires IGCS Connector 2.7 in ReShade.";
    uint64_t frames=0;
    Clock::time_point start{};
    bool Fail(const char* reason,const char* text) {
        if(addon) FreeLibrary(addon);
        addon=nullptr;get=nullptr;destination=nullptr;status=text;
        LOG_WARN("connector.connect source=menu outcome=rejected reason=%s",reason);
        return false;
    }
public:
    // The render thread owns the connection and the add-on buffer. Never load a file by path.
    bool Attach() {
        if(destination) return true;
        const auto begin=Clock::now();
        if(!GetModuleHandleExW(0,L"IgcsConnector.addon64",&addon))
            return Fail("missing","Enable IgcsConnector.addon64 in ReShade first.");
        auto init=reinterpret_cast<Connect>(GetProcAddress(addon,"connectFromCameraTools"));
        get=reinterpret_cast<Buffer>(GetProcAddress(addon,"getDataFromCameraToolsBuffer"));
        if(!init || !get) return Fail("api","Unsupported connector exports.");
        if(get()) return Fail("occupied","Connector already in use. Start with one camera tool.");
        // The add-on caches the four function pointers and has no unbind operation. Keep
        // their code mapped after explicit mod deactivation until the host exits.
        HMODULE self{};
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
             reinterpret_cast<LPCWSTR>(&session),&self))
            return Fail("lifetime","Cannot guarantee callback lifetime.");
        if(!init() || !(destination=get())) return Fail("handshake","Connector handshake failed.");
        session.Enable(true);frames=0;start=Clock::now();
        mask=EffectCapabilities(addon);
        LOG_INFO("connector.effects source=connect mask=%u snapshot=%d interpolate=%d mode=discovery_only",
                 mask, !!(mask & 8), !!(mask & 512));
        status="Linked. Lock the camera before starting a capture.";
        LOG_INFO("connector.connect source=menu outcome=attached bytes=%zu ms=%.2f",sizeof(Frame),
                 std::chrono::duration<double,std::milli>(start-begin).count());
        return true;
    }
    Flight::LinkState Present() {
        if(!destination) return {Flight::Feed::Disconnected};
        Frame f=session.Get();
        std::memcpy(destination,&f,sizeof(f));
        ++frames;
        return {f.enabled ? Flight::Feed::Sent : session.Enabled() ? Flight::Feed::NoPose : Flight::Feed::Paused, mask};
    }
    void Suspend(bool pause) {
        if(!destination) return;
        session.Enable(!pause);
        status=pause?"Camera feed paused.":"Linked. Lock the camera before starting a capture.";
        Present();
    }
    void Shutdown() {
        if(!destination) return;
        Suspend(true);
        LOG_INFO("connector.close source=unload frames=%llu elapsed_s=%.3f",
                 static_cast<unsigned long long>(frames),std::chrono::duration<double>(Clock::now()-start).count());
        destination=nullptr;
        get=nullptr;
        FreeLibrary(addon);
        addon=nullptr;
    }
    void Draw() {
        if(!ImGui::CollapsingHeader("ReShade camera link")) return;
        static ImHelpers::LayoutLog layout;
        layout.Observe("Features/ReShadeCamera",ImGui::GetFontSize()*15);
        ImGui::TextWrapped("%s",status);
        ImGui::TextWrapped("Connect can pin this DLL until game exit, even if the handshake fails. Do not run another camera tool.");
        if(destination) {
            ImGui::TextWrapped("Effect API exports: snapshot %s, blend %s. Detection only.",
                mask & 8 ? "yes" : "no", mask & 512 ? "yes" : "no");
            const bool enabled=session.Enabled();
            if(ImGui::Button(enabled?"Pause camera feed":"Resume camera feed")) Suspend(enabled);
        } else {
            ImGui::TextWrapped("For screenshots, lock manual movement and stop playback, recording and both shake modes.");
            if(ImGui::Button("Connect to ReShade")) Attach();
        }
    }
};
inline Link link;
}
