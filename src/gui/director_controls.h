#pragma once
#include "core/config/config.h"
#include "core/free_camera.h"
#include "gui/helpers.h"

namespace ImHelpers {
template<class T>
inline void CommitControl(ConVar<T>& option, T value) {
    option.SetValueFromUI(value);
    IConVar::anyChangeByUi = true;
    LOG_INFO("ui.control source=menu section=%s option=%s outcome=changed",option.GetSection(),option.GetName());
}
inline void ToggleControl(const char* label, ConVar<bool>& option) {
    bool value = option;
    if (ImGui::Checkbox(label,&value)) CommitControl(option,value);
}
inline void DragControl(const char* label, ConVar<float>& option, float step, float lo, float hi) {
    float value = option;
    if (ImGui::DragFloat(label,&value,step,lo,hi,"%.3f",ImGuiSliderFlags_AlwaysClamp)) option.SetValue(value);
    if (ImGui::IsItemDeactivatedAfterEdit()) CommitControl(option,float(option));
}

inline void MotionPanel(FreeCamera& camera) {
    const bool compact = ImGui::GetContentRegionAvail().x <
        ImGui::CalcTextSize("Shake & smoothing").x + 2*ImGui::GetFrameHeight();
    if (!ImGui::CollapsingHeader(compact ? "Motion###shot-motion" : "Shake & smoothing###shot-motion")) return;
    static LayoutLog layout;
    layout.Observe("Features/Shake+Damping",ImGui::GetFontSize()*16);
    ImGui::TextWrapped("Shake affects only the displayed view. Movement lock holds manual shots steady.");
    const float labelWidth = std::max(ImGui::CalcTextSize("Travel (cm)").x, ImGui::CalcTextSize("Angle (deg)").x)
        + ImGui::GetStyle().ItemInnerSpacing.x + 2;
    ImGui::PushItemWidth(std::max(1.f, ImGui::GetContentRegionAvail().x - labelWidth));
    auto shake = [](const char* title, FreeCamera::ShakeOptions& options) {
        ImGui::PushID(title);
        ToggleControl(title,options.enabled);
        if (options.enabled) {
            DragControl("Travel (cm)",options.centimetres,.025f,0,100);
            DragControl("Angle (deg)",options.degrees,.01f,0,15);
            DragControl("Rate (Hz)",options.hz,.02f,.05f,30);
            int seed = options.seed;
            if (ImGui::InputInt("Seed",&seed,0,0,ImGuiInputTextFlags_EnterReturnsTrue))
                CommitControl(options.seed,seed);
            Tooltip("Enter a number from 0 to 1,000,000 and press Enter. Reuse it for repeatable motion.");
        }
        ImGui::PopID();
    };
    shake("Manual shake", camera.manualShake);
    shake("Timeline shake", camera.timelineShake);
    ImGui::SeparatorText("Smoothing");
    ImGui::TextWrapped("Higher damping stops motion sooner.");
    for (auto channel : camera.DampingControls()) {
        ImGui::PushID(channel.label);
        ToggleControl(channel.label, channel.enabled);
        if (channel.enabled) DragControl("Damping",channel.rate,.1f,.1f,60.f);
        ImGui::PopID();
    }
    ImGui::PopItemWidth();
    ImGui::BeginDisabled(!camera.IsEnabled());
    if (ImGui::Button("Clear inertia")) camera.RequestClearMotion();
    ImGui::EndDisabled();
}

inline void GamepadPanel(Config& cfg, Input& input) {
    if (!ImGui::CollapsingHeader("Controller")) return;
    static LayoutLog layout;
    layout.Observe("Keybinds/Controller",ImGui::GetFontSize()*16);
    ImGui::TextWrapped("XInput player 1. Choosing an occupied button swaps actions. NONE unbinds it.");
    ToggleControl("Disable pad",input.DisablePad());
    ToggleControl("Swap sticks",input.SwapSticks());
    ToggleControl("Swap triggers",input.SwapTriggers());
    ImGui::PushItemWidth(std::max(1.f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Deadzone").x - ImGui::GetStyle().ItemInnerSpacing.x - 2));
    DragControl("Deadzone",input.StickDeadzone(),.005f,0,1);
    ImGui::PopItemWidth();
    static bool failed = false;
    auto layoutValue = cfg.ControllerBindings();
    const float width = ImGui::GetContentRegionAvail().x;
    const bool narrow = width < ImGui::GetFontSize()*17;
    for (size_t i = 0; i < layoutValue.values.size(); ++i) {
        ImGui::PushID(int(i));
        ImGui::TextUnformatted(Pad::actions[i].label);
        if (!narrow) ImGui::SameLine(ImGui::GetCursorPosX()+width*0.49f);
        ImGui::SetNextItemWidth(-1);
        const auto button = layoutValue.values[i];
        if (ImGui::BeginCombo("##binding",button<Pad::Invalid ? Pad::buttons[button].token : "Invalid")) {
            for (size_t j=0; j<std::size(Pad::buttons); ++j) {
                if (ImGui::Selectable(Pad::buttons[j].token,j==button)) {
                    failed = !cfg.AssignButton(i,j);
                    layoutValue = cfg.ControllerBindings();
                }
            }
            ImGui::EndCombo();
        }
        if (const char* issue=layoutValue.Issue(i)) ImGui::TextWrapped("Disabled (%s). Choose NONE to clear.",issue);
        ImGui::PopID();
    }
    if (failed) ImGui::TextWrapped("Change failed. Check conflicts or reload config and try again.");
    ImGui::TextWrapped("After reconnect or edits, release buttons and center sticks and triggers.");
}
}
