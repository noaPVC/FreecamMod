#include "gui/timeline/timeline_window.h"
#include "core/config/config.h"
#include "core/input/input.h"
#include "core/input/action_system.h"
#include "utils/time.h"

void TimelineWindow::Render() {
    if (!is_visible) return;
    const bool reset = generation != timeline.Generation();
    const int frame = ImGui::GetFrameCount();
    if (reset || frame != lastFrame + 1) {
        fovWidget.Reset();
        posWidget.Reset();
        rotWidget.Reset();
        was_clicked_in_timestamps_zone = false;
        generation = timeline.Generation();
        errorUntil = 0;
    }
    lastFrame = frame;
    const float duration = timeline.GetMaxTime();
    const float time = timeline.GetTime();
    const bool active = timeline.IsPlaying();
    const bool live = timeline.SyncEditor();
    const bool shortcuts = !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    const bool ownsInput = shortcuts && input.GetInputSource() == InputSource::Timeline;
    if (ownsInput && !active) {
        if (actionMgr.IsJustPressed(ActionType::TimelineSelectAllKeyframes)) timeline.SelectAllKeyframes();
        if (actionMgr.IsJustPressed(ActionType::TimelineDeleteSelectedKeyframes)) timeline.DeleteSelectedKeyframes();
    }
    const int wheel = ownsInput && input.IsPressed(VK_CONTROL) ? int(input.GetScrollDelta()*5) : 0;
    cfg.SetPixelsPerSecond(std::clamp(cfg.pixels_per_second,1,1000) + wheel, duration);
    cfg.snap_pixels = std::clamp(cfg.snap_pixels, 1, 100);

    const auto title = "Timeline  " + TimeToString(time, TimeFormat::MINUTES_SECONDS_MILLISECONDS) + "###timeline";
    if (!ImGui::Begin(title.c_str(), &is_visible, is_mouse_under_titlebar ? ImGuiWindowFlags_NoMove : 0)) {
        ImGui::End();
        return;
    }
    const float font = ImGui::GetFontSize();
    const float width = std::min(float(std::clamp(cfg.sidebar_width, 60, 1000)),
        std::max(5*font, ImGui::GetContentRegionAvail().x * 0.53f));
    const float height = std::max(ImGui::GetFrameHeight()+2, float(std::clamp(cfg.track_height,10,200)));
    static ImHelpers::LayoutLog layout;
    layout.Observe("Timeline/Playback", width + font*8);
    is_mouse_under_titlebar = ImGui::GetCursorScreenPos().y < ImGui::GetMousePos().y;
    is_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {4,0});
    ImGui::BeginChild("##sidebar", {width, height*4}, false, ImGuiWindowFlags_NoScrollbar);
    ImGui::BeginChild("##header", {width, height}, false, ImGuiWindowFlags_NoScrollbar);
    ImGui::BeginDisabled(active || !live);
    const bool add = ImGui::Button("+##add_all") || (shortcuts && actionMgr.IsJustPressed(ActionType::TimelineAddAllKeyframes));
    bool ok = !add || active || !live || timeline.AddAllKeyframes(time);
    ImHelpers::TooltipWithShortcut("Add all keys at playhead", config.GetKeybindString(ActionType::TimelineAddAllKeyframes).c_str());
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool canPlay = live && timeline.Document().Count();
    ImGui::BeginDisabled(!canPlay && !active);
    const bool clicked = ImGui::Button(active ? "Pause" : "Play", {-1,0});
    if (clicked || (ownsInput && actionMgr.IsJustPressed(ActionType::TimelinePlayPause))) {
        const char* source = clicked ? "menu" : "key";
        if (active) timeline.StopPlay(source);
        else if (canPlay) timeline.Play(source);
    }
    ImHelpers::TooltipWithShortcut("Play/Pause", config.GetKeybindString(ActionType::TimelinePlayPause).c_str());
    ImGui::EndDisabled();
    ImGui::EndChild();
    const bool editable = !active && !timeline.IsPlaying();
    ImGui::BeginDisabled(!editable || !live);
    ok &= fovWidget.DrawSidebar(timeline, time, width, height);
    ok &= posWidget.DrawSidebar(timeline, time, width, height);
    ok &= rotWidget.DrawSidebar(timeline, time, width, height);
    ImGui::EndDisabled();
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("##lanes", {0, height*4 + ImGui::GetStyle().ScrollbarSize}, false, ImGuiWindowFlags_HorizontalScrollbar);
    if (reset) ImGui::SetScrollX(0);
    const auto origin = ImGui::GetCursorScreenPos();
    auto* draw = ImGui::GetWindowDrawList();
    const float scroll = ImGui::GetScrollX();
    cfg.track_visible_width = std::max(1, int(ImGui::GetWindowWidth()) - 8);
    const int pps = cfg.pixels_per_second;
    const int stride = std::max(1, int(std::ceil(font * 4 / pps)));
    const int start = std::max(0,int(scroll/pps)/stride*stride);
    const int end = std::min(int(duration),int((scroll + cfg.track_visible_width)/pps) + 1);
    const int divisions = stride == 1 && pps >= 60 ? 10 : 1;
    for (int sec = start; sec <= end; sec += stride) {
        const float x = origin.x + sec*pps;
        draw->AddLine({x,origin.y}, {x,origin.y + height/2}, IM_COL32_WHITE);
        draw->AddText({x+5,origin.y + (height-font)/2}, IM_COL32_WHITE, TimeToString(float(sec)).c_str());
        for (int i = 1; i < divisions; ++i) {
            const float minor = x + float(i*pps)/divisions;
            if (minor > origin.x + cfg.TrackWidth(duration)) break;
            draw->AddLine({minor,origin.y}, {minor,origin.y + height*0.25f}, IM_COL32(155,155,155,255));
        }
    }
    ImGui::Dummy({float(cfg.TrackWidth(duration))+8,height});
    if (editable && ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        was_clicked_in_timestamps_zone = true;
    if (editable && was_clicked_in_timestamps_zone && ImGui::IsMouseDown(ImGuiMouseButton_Left))
        timeline.SetTime(cfg.PixelsToTime(cfg.SnapPixelsToGrid(int(ImGui::GetMousePos().x - origin.x))));
    else was_clicked_in_timestamps_zone = false;

    const ImVec4 bg1{0.06f,0.06f,0.07f,1}, bg2{0.09f,0.09f,0.10f,1};
    ok &= fovWidget.DrawLane(duration, height, bg2, editable, reset);
    ok &= posWidget.DrawLane(duration, height, bg1, editable, reset);
    ok &= rotWidget.DrawLane(duration, height, bg2, editable, reset);
    const float x = origin.x + cfg.TimeToPixels(time);
    draw->AddLine({x,origin.y}, {x,origin.y + height*4}, IM_COL32_WHITE);
    draw->AddTriangleFilled({x-6,origin.y}, {x+6,origin.y}, {x,origin.y+7}, IM_COL32_WHITE);
    ImGui::EndChild();
    ImGui::PopStyleVar();
    if (!ok) {
        if (ImGui::GetTime() >= errorUntil) LOG_WARN("timeline.edit outcome=rejected reason=range_collision_or_limit limit=%zu", SequenceLimits::Keys);
        errorUntil = ImGui::GetTime() + 4;
    }
    if (ImGui::GetTime() < errorUntil) ImGui::TextWrapped("Check value bounds, overlapping keys or the 18,000-key limit.");
    else if (!live) ImGui::TextDisabled("Enable freecam to record keys or play.");
    ImGui::End();
}
