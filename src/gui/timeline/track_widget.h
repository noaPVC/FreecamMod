#pragma once
#include "gui/timeline/track_editor.h"
#include "gui/timeline/keyframes_editor.h"
#include "gui/helpers.h"
#include "core/timeline/timeline.h"

template<typename T>
class TrackWidget {
    Track<T>& track;
    const TimelineConfig& cfg;
    std::string name;
    bool dragging = false;
    float delta = 0;

public:
    TrackWidget(std::string name, Track<T>& track, const TimelineConfig& cfg)
        : track(track), cfg(cfg), name(std::move(name)) {}

    void Reset() { dragging = false; delta = 0; }

    bool DrawSidebar(Timeline& timeline, float time, float width, float height) {
        ImGui::PushID(this);
        ImGui::BeginChild("##sidebar_header", ImVec2(width, height), false, ImGuiWindowFlags_NoScrollbar);
        bool ok = true;
        if (ImGui::Button("+")) ok = track.AddKeyframe(time);
        ImHelpers::Tooltip("Add or update key at the playhead");
        ImGui::SameLine();
        T data = track.GetData();
        ImGui::SetNextItemWidth(std::max(1.f, ImGui::GetContentRegionAvail().x -
            ImGui::CalcTextSize(name.c_str()).x - ImGui::GetStyle().ItemInnerSpacing.x));
        if (TrackEditor<T>::DrawValue(name, data)) {
            ok = track.AddKeyframe({data, time});
            if (ok) {
                track.SetData(data);
                if constexpr (!std::is_same_v<T, Quaternion>) timeline.Preview(data);
            }
        }
        ImGui::EndChild();
        ImGui::PopID();
        return ok;
    }

    bool DrawLane(float duration, float height, ImVec4 bg, bool editable, bool resetScroll) {
        ImGui::PushID(this);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, bg);
        bool ok = true;
        ImGui::BeginChild("##lane", ImVec2(float(cfg.TrackWidth(duration)) + 8, height), false, ImGuiWindowFlags_NoScrollbar);
        auto* draw = ImGui::GetWindowDrawList();
        const auto origin = ImGui::GetCursorScreenPos();
        const float radius = std::min(height * 0.3f, ImGui::GetFontSize()*0.35f);
        const auto& keys = track.GetKeyframes();
        if (!editable || resetScroll) Reset();
        if (editable && ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            const auto click = ImGui::GetMousePos();
            const auto x = click.x - origin.x;
            auto hit = keys.end();
            float best = radius + 1;
            if (std::abs(click.y - origin.y - height/2) <= radius + 2) {
                for (auto it = keys.begin(); it != keys.end(); ++it) {
                    const float distance = std::abs(cfg.TimeToPixels(it->time) - x);
                    if (distance < best) { hit = it; best = distance; }
                }
            }
            if (!ImGui::GetIO().KeyShift && (hit == keys.end() || !hit->is_selected)) track.SelectAll(false);
            if (hit != keys.end()) {
                track.Select(hit - keys.begin(), true);
                dragging = true;
            }
        }
        if (dragging) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) delta = ImGui::GetMouseDragDelta().x;
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                if (delta && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                    ok = KeyframesEditor<T>::Move(track, delta, duration, cfg);
                    LOG_INFO("timeline.move source=lane track=%s accepted=%d keys=%zu", name.c_str(), ok, keys.size());
                }
                Reset();
            }
        }
        const float left = draw->GetClipRectMin().x - origin.x - radius;
        const float right = draw->GetClipRectMax().x - origin.x + radius;
        // A dragged selection can enter from outside the viewport.
        auto first = std::lower_bound(keys.begin(), keys.end(), left - std::abs(delta),
            [&](auto& key, float x) { return cfg.TimeToPixels(key.time) < x; });
        int previous = -100;
        for (auto it = first; it != keys.end(); ++it) {
            int x = cfg.TimeToPixels(it->time);
            if (x > right + std::abs(delta)) break;
            if (it->is_selected && delta) x = cfg.SnapPixelsToGrid(int(x + delta));
            x = std::clamp(x, 0, cfg.TrackWidth(duration));
            if (x < left || x > right || (x == previous && !it->is_selected)) continue;
            previous = x;
            draw->AddCircle({origin.x + x, origin.y + height/2}, radius,
                it->is_selected ? IM_COL32(255,215,70,255) : IM_COL32_WHITE, 4, 2);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopID();
        return ok;
    }
};
