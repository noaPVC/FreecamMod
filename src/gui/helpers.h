#pragma once
#include <cmath>
#include "imgui.h"
#include "utils/debug.h"

namespace ImHelpers {
    // Report layout changes at most once a second during resize, without sampling screen contents.
    struct LayoutLog {
        ImVec2 lastSize{};
        float lastDpi = 0;
        bool wasNarrow = false;
        double nextReport = 0;

        void Observe(const char* panel, float minimumWidth) {
            const auto size = ImGui::GetWindowSize();
            const float available = ImGui::GetContentRegionAvail().x;
            const float dpi = ImGui::GetStyle().FontScaleDpi;
            const bool narrow = available < minimumWidth;
            if (ImGui::GetTime() < nextReport) return;
            if (lastDpi == dpi && narrow == wasNarrow && std::abs(size.x - lastSize.x) < 48 &&
                std::abs(size.y - lastSize.y) < 48) return;
            Logger::Log(narrow ? "WARN" : "INFO",
                "ui.layout panel=%s width=%.0f height=%.0f available=%.0f min_width=%.0f dpi=%.2f narrow=%d",
                panel, size.x, size.y, available, minimumWidth, dpi, narrow);
            lastSize = size;
            lastDpi = dpi;
            wasNarrow = narrow;
            nextReport = ImGui::GetTime() + 1;
        }
    };

    inline void Tooltip(const char* text, ImGuiHoveredFlags flags = ImGuiHoveredFlags_DelayNormal) {
		if (ImGui::IsItemHovered(flags)) {
			ImGui::BeginTooltip();
			ImGui::TextUnformatted(text);
			ImGui::EndTooltip();
		}
    }

    inline void TooltipWithShortcut(const char* text, const char* shortcut, ImGuiHoveredFlags flags = ImGuiHoveredFlags_DelayNormal) {
        if (ImGui::IsItemHovered(flags)) {
            ImGui::BeginTooltip();
            ImGui::TextUnformatted(text);
            ImGui::SameLine();
            ImGui::TextDisabled("[%s]", shortcut);
            ImGui::EndTooltip();
        }
    }
}
