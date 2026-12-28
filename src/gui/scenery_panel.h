#pragma once
#include "core/features/scenery_gate.h"
#include "hook/grid_stream.h"
#include "gui/helpers.h"

namespace SceneryGate {
inline void Panel() {
    if (!ImGui::CollapsingHeader("Camera scenery")) return;
    static ImHelpers::LayoutLog layout;
    layout.Observe("Features/CameraScenery", ImGui::CalcTextSize("Follow camera    Range 1000 m").x);
    if (!gate.ready) {
        ImGui::TextWrapped("Filter unavailable. The map overlay stays visible.");
        return;
    }
    auto& budget=SceneryBudget::control;
    bool adaptive=budget.enabled;
    if (ImGui::Checkbox("Adapt to GPU budget",&adaptive)) budget.Configure(adaptive);
    ImHelpers::Tooltip("Reduces extra scenery range under pressure. Critical or missing data disarms camera streaming.");
    if (adaptive) {
        const auto ms=Now();
        ImGui::TextWrapped("%s   Effective range %u m",SceneryBudget::Label(budget.Read(ms)),budget.Range(gate.range.load(),ms));
    }
#ifdef FREECAM_GRID
    Grid::Panel();
#endif
    const auto state = gate.Read(Now());
    const bool automatic=gate.coverage.Enabled();
    const auto* area=gate.coverage.Active(gate.coverage.token.load());
    if (automatic) {
        if (area) {
            const auto b=area->block;
            ImGui::TextWrapped("m%02u_%02u_%02u_%02u   %s",unsigned(b.area),unsigned(b.x),unsigned(b.z),unsigned(b.variant),Label(state.reason));
            ImGui::TextWrapped("Overlay   %u map pieces, %u linked objects",area->expanded,area->assets);
        } else ImGui::TextWrapped("Automatic scenery   %zu maps   %s",gate.coverage.areas.size(),
            state.reason==Reason::Area?"No override for this map":Label(state.reason));
    } else ImGui::TextWrapped("Group %u   %s", gate.profile.scene.Group(), Label(state.reason));
    int mode = automatic ? int(gate.mode.load()==Mode::Pass) : int(gate.mode.load());
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##scenery-mode", &mode, automatic?"Follow camera\0Pass all draws\0":"Follow camera\0Hide extras\0Show extras\0")) {
        gate.mode = automatic && mode ? Mode::Pass : Mode(mode);
        gate.Report("menu");
    }
    if (mode == int(Mode::Follow)) {
        int range = int(gate.range.load());
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderInt("##scenery-distance", &range, 25, 1000, "Range  %d m", ImGuiSliderFlags_AlwaysClamp))
            gate.range = unsigned(range);
        if (ImGui::IsItemDeactivatedAfterEdit()) gate.Report("range");
        ImHelpers::Tooltip("Distance to the nearest visible bounds. Hold for 0.3 s on exit.");
        if (automatic && area && state.Valid())
            ImGui::TextWrapped("In range or protected   %u / %zu models",gate.coverage.wanted.load(),area->parts.size());
        else if (!automatic && state.Valid()) ImGui::TextWrapped("Requested   %u / %u", unsigned(std::popcount(state.visible)), gate.profile.count);
    }
    ImGui::TextWrapped("Draws matched   %llu    Hidden   %llu", gate.matched.load(), gate.hidden.load());
    if (automatic) ImGui::TextWrapped("Range applies to exact model matches. Other scenery uses the game culling. Counts are cumulative.");
    else if (!state.Valid()) ImGui::TextWrapped("Passing through. Enable Freecam near the fog gate.");
    else if (!gate.matched.load() && gate.rejected.load())
        ImGui::TextWrapped("No match. %llu draws failed the layout checks. See dynamic.layout.", gate.rejected.load());
    else if (!gate.matched.load()) ImGui::TextWrapped("Waiting for a matching draw. Aim at the upper trunk.");
    else ImGui::TextWrapped("Applies to tagged scenery only. Counts are cumulative.");
}
}
