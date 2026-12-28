#pragma once
#include <functional>

class FlightTrace;
namespace Overlay {
	using render_callback_t = std::function<void(void)>;
	using imgui_init_callback_t = std::function<void(void)>;

	bool IsInitialized();

	void InitializeOverlay(FlightTrace& trace);
	void UninitializeOverlay(bool processDetach = false);

	void SetRenderCallback(render_callback_t callback);
	void SetImGuiInitCallback(imgui_init_callback_t callback);
}
