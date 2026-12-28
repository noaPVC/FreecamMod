#pragma once
#include "core/timeline/sequence_library.h"
#include "gui/helpers.h"
#ifdef FREECAM_IGCS
#include "gui/connector/connector_link.h"
#endif

class SequencePanel {
    Timeline& timeline;
    SequenceLibrary library;
    ImHelpers::LayoutLog layout;
    bool initialized = false;
    std::string choice, pendingLoad;
    char name[Fcseq::MaxName + 2]{};
    bool badDuration = false;
    float timelineRate=1, timelineLead=0;

    void Switch() {
        const bool ok = pendingLoad.empty() ? library.New(true) : library.Load(pendingLoad, true);
        if (ok) { choice = library.Name(); badDuration = false; }
    }

    static void Fit(const char* label) {
        const auto& style = ImGui::GetStyle();
        if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + ImGui::CalcTextSize(label).x +
            2 * style.FramePadding.x < ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x)
            ImGui::SameLine();
    }

    template<class T>
    void Mode(const char* label, Track<T>& track) {
        constexpr const char* names[] = {"Linear", "Catmull-Rom"};
        int mode = int(track.GetInterpolationType());
        if (ImGui::Combo(label, &mode, names, 2)) {
            track.SetInterpolationType(static_cast<InterpolationType>(mode));
            LOG_INFO("timeline.mode source=sequencer track=%s mode=%d", label, mode);
        }
    }

public:
    explicit SequencePanel(Timeline& target) : timeline(target), library(target) {}
    void Draw(const std::filesystem::path& directory, bool& visible) {
        const bool active = timeline.IsPlaying();
        if (!initialized && !active) {
            initialized = true;
            library.SetDirectory(directory);
            library.Refresh();
        }
        layout.Observe("Sequencer/Library+Motion", ImGui::GetFontSize()*17);
        const char* toggle = visible ? "Hide timeline" : "Show timeline";
        if (ImGui::Button(toggle)) {
            visible = !visible;
            LOG_INFO("ui.timeline source=sequencer visible=%d", visible);
        }
        Fit("Playing");
        if (active) ImGui::TextDisabled("Playing");
        else ImGui::TextDisabled("%zu keys", timeline.Document().Count());
        ImGui::TextWrapped("%s%s", library.Name().empty() ? "Untitled" : library.Name().c_str(),
            library.Dirty() ? "  * unsaved" : "");

        ImGui::BeginDisabled(active);
        const float button = ImGui::CalcTextSize("Refresh").x + 2 * ImGui::GetStyle().FramePadding.x;
        const bool wide = ImGui::GetContentRegionAvail().x > button + 10 * ImGui::GetFontSize();
        ImGui::SetNextItemWidth(wide ? -button - ImGui::GetStyle().ItemSpacing.x : -1);
        if (ImGui::BeginCombo("##Timelines", choice.empty() ? "Saved timelines" : choice.c_str())) {
            if (library.Files().empty()) ImGui::TextDisabled("No timelines found");
            for (const auto& file : library.Files()) {
                if (ImGui::Selectable(file.c_str(), file == choice)) choice = file;
                if (file == choice) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (wide) ImGui::SameLine();
        if (ImGui::Button("Refresh")) {
            library.Refresh();
            choice.clear();
        }
        bool create = ImGui::Button("New");
        Fit("Load");
        ImGui::BeginDisabled(choice.empty());
        const bool load = ImGui::Button("Load");
        ImGui::EndDisabled();
        if (create || load) {
            pendingLoad = create ? "" : choice;
            if (library.Dirty()) ImGui::OpenPopup("Discard changes?");
            else Switch();
        }
        Fit("Save");
        const bool save = ImGui::Button("Save");
        Fit("Save As...");
        const bool saveAs = ImGui::Button("Save As...");
        if (save && !library.Name().empty()) library.Save();
        if (saveAs || (save && library.Name().empty())) {
            name[0] = 0;
            ImGui::OpenPopup("Save timeline as");
        }
        if (ImGui::BeginPopupModal("Discard changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Unsaved keys and settings will be lost.");
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::SetItemDefaultFocus();
            ImGui::SameLine();
            if (ImGui::Button("Discard and continue")) {
                Switch();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopupModal("Save timeline as", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("1-40 letters, digits, _ or -");
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::SetNextItemWidth(ImGui::GetFontSize()*18);
            const bool enter = ImGui::InputTextWithHint("##name","Timeline name",name,sizeof(name),ImGuiInputTextFlags_EnterReturnsTrue);
            const bool valid = Fcseq::SafeName(name);
            ImGui::BeginDisabled(!valid);
            if ((ImGui::Button("Save new file") || enter) && valid && library.SaveAs(name)) {
                choice = library.Name();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            if (!valid && *name) ImGui::TextWrapped("Invalid or reserved name");
            else if (!library.Success()) ImGui::TextWrapped("%s", library.Status().c_str());
            ImGui::EndPopup();
        }
        if (active) ImGui::TextWrapped("Pause to switch or edit timelines.");
        else ImGui::TextWrapped("%s", library.Status().c_str());

        ImGui::SeparatorText("Playback");
        static ImHelpers::LayoutLog playbackLayout;
        playbackLayout.Observe("Sequencer/Playback",ImGui::GetFontSize()*15);
        int mode=int(timeline.PlaybackMode());
        const char* modes[]={"Once","Loop","Ping-pong","Reverse once"};
        float speed=timeline.Rate(),lead=timeline.Lead();
        ImGui::SetNextItemWidth(-1);
        bool edit=ImGui::Combo("##Playback mode",&mode,modes,4);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##Rate",&speed,.1f,4.f,"Speed  %.2f x",ImGuiSliderFlags_AlwaysClamp))
            timelineRate=speed;
        if (ImGui::IsItemDeactivatedAfterEdit()) { speed=timelineRate; edit=true; }
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##Lead",&lead,0.f,10.f,"Start hold  %.1f s",ImGuiSliderFlags_AlwaysClamp))
            timelineLead=lead;
        if (ImGui::IsItemDeactivatedAfterEdit()) { lead=timelineLead; edit=true; }
        ImHelpers::Tooltip("Hold the starting view before motion. Playback settings stay in this session.");
        if (ImGui::Button("Reset playback")) { mode=0; speed=1; lead=0; edit=true; }
        if (edit) timeline.Configure(Timeline::Repeat(mode),speed,lead);
        if (timeline.Remaining()>0) ImGui::TextWrapped("Holding %.1f s",timeline.Remaining());
        ImGui::SeparatorText("Motion");
        bool relative = timeline.Relative();
        if (ImGui::Checkbox("Follow player position", &relative)) timeline.SetRelative(relative);
        ImHelpers::Tooltip("Each Play anchors translation to the player. Session only. No rotation follow or player movement.");
        if (const char* issue = timeline.RelativeIssue()) ImGui::TextWrapped("%s",issue);
        const float width = std::max(ImGui::GetFrameHeight()*2, ImGui::GetContentRegionAvail().x - ImGui::GetFontSize()*6);
        ImGui::PushItemWidth(width);
        float duration = timeline.GetMaxTime();
        if (ImGui::InputFloat("Seconds", &duration, 0, 0, "%.6g", ImGuiInputTextFlags_EnterReturnsTrue)) {
            badDuration = !timeline.SetMaxTime(duration);
            LOG_INFO("timeline.duration source=sequencer accepted=%d", !badDuration);
        }
        ImHelpers::Tooltip("Press Enter. Duration must cover every key and be at most one hour.");
        if (badDuration) ImGui::TextWrapped("Enter a positive duration up to 3600 s covering every key.");
        bool constant = timeline.Document().constantSpeed;
        if (ImGui::Checkbox("Constant speed", &constant)) timeline.SetMotion(constant, timeline.Document().ease);
        ImHelpers::Tooltip("Redistribute position by distance between holds. Linear easing gives uniform speed.");
        constexpr const char* ease[] = {"Linear", "Ease in", "Ease out", "Smooth in-out"};
        int e = int(timeline.Document().ease);
        if (ImGui::Combo("Easing", &e, ease, 4)) timeline.SetMotion(constant, static_cast<Ease>(e));
        ImHelpers::Tooltip("Warp time from the first to last key of each track independently.");
        ImGui::SeparatorText("Interpolation");
        Mode("Position", timeline.GetPosTrack());
        Mode("Rotation", timeline.GetRotTrack());
        Mode("FOV", timeline.GetFovTrack());
        ImGui::PopItemWidth();
        ImGui::EndDisabled();
#ifdef FREECAM_IGCS
        CameraLink::link.DrawEffects(timeline.Generation(),timeline.GetTime(),timeline.IsPlaying());
#endif
    }
};
