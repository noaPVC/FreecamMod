#pragma once
#include "core/features/flight_trace.h"
#include "gui/helpers.h"
#include <bit>

namespace ImHelpers {
inline void CenterControl(bool& enabled) {
    static LayoutLog layout;
    layout.Observe("Features/FlightTrace/Center", ImGui::CalcTextSize("Measure center").x + ImGui::GetFrameHeight());
    if (ImGui::Checkbox("Measure center", &enabled))
        LOG_INFO("trace.center source=menu next_trace=%d", enabled);
    ImGui::TextWrapped("Optional 64 x 64 brightness, color and detail measurements. No images saved.");
}

inline void SceneStatus(const FlightTrace::Snapshot& view) {
    static LayoutLog layout;
    layout.Observe("Features/FlightTrace/Scene", ImGui::GetFontSize() * 15);
    const auto& s = view.last;
    const auto& r = view.latestRender;
    if (view.measure) {
        const auto& m = view.latestMeasurement;
        if (m.probe == Flight::Probe::Ready)
            ImGui::TextWrapped("Center #%u   Luma %.3f   Edges %.3f", m.number, m.stats.luma, m.stats.edges);
        else ImGui::TextWrapped("Center measurement: %s", m.number ? Flight::ProbeName(m.probe) : "no result");
    }
    if (r.number) {
        ImGui::TextWrapped("Buffer %u x %u   Peak gap %.1f ms", r.surface.width, r.surface.height, view.summary.maxPresentGap);
        if (r.surface.local) ImGui::TextWrapped("GPU local %.0f / %.0f MiB", r.surface.local->used / 1048576.,
            r.surface.local->limit / 1048576.);
        else ImGui::TextWrapped("GPU memory unavailable");
    } else ImGui::TextWrapped("Waiting for render data");
    if (view.topic == Flight::Topic::Lighting || view.topic == Flight::Topic::Effects) {
        if (s.flags.timing.run) ImGui::TextWrapped("Play %u   %.3f / %.3f s", s.flags.timing.run, s.flags.timing.time,
            s.flags.timing.end);
        else ImGui::TextWrapped("Mark A and B during one playback to test timing.");
        if (view.topic == Flight::Topic::Lighting) {
            if (s.flags.day.available) ImGui::TextWrapped("Cycle request %s   Step %d", s.flags.day.cycling ? "on" : "off",
                s.flags.day.step);
            else ImGui::TextWrapped("Cycle control unavailable");
        } else if (r.number) ImGui::TextWrapped("IGCS feed: %s", Flight::FeedName(r.surface.link.feed));
    } else {
        if (s.actors) ImGui::TextWrapped("Actor update list %u   Budgets %u / %u", s.actors->priorityCount,
            s.actors->nearBudget, s.actors->farBudget);
        else ImGui::TextWrapped("Actor context unavailable");
        if (s.nearPlane && s.aspect) ImGui::TextWrapped("Near %.3f m   Aspect %.3f", *s.nearPlane, *s.aspect);
    }
}

inline void VisibilityControls(FlightTrace& trace, const FlightTrace::Snapshot& view,
                               const char* shortcut, const char* issue) {
    static LayoutLog markerLayout;
    const auto& labels = Flight::topics[unsigned(view.topic)];
    ImGui::TextUnformatted("Marker type");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##traceTopic", labels.title)) {
        for (unsigned i = 0; i < unsigned(Flight::Topic::Count); ++i)
            if (ImGui::Selectable(Flight::topics[i].title, i == unsigned(view.topic))) trace.SelectTopic(Flight::Topic(i));
        ImGui::EndCombo();
    }
    const float buttonWidth = ImGui::CalcTextSize(labels.first).x + ImGui::CalcTextSize(labels.second).x
        + 4 * ImGui::GetStyle().FramePadding.x + ImGui::GetStyle().ItemSpacing.x;
    markerLayout.Observe("Features/FlightTrace/VisibilityMarks", buttonWidth);
    if (issue) ImGui::TextWrapped("Marker key disabled (%s)", issue);
    else ImGui::TextWrapped("[%s] %s", shortcut, view.second ? labels.second : labels.first);
    ImGui::BeginDisabled(!view.capturing || !view.count || view.marks >= FlightTrace::MarkCapacity);
    if (ImGui::Button(labels.first)) trace.Mark(FlightTrace::Event::Missing);
    if (ImGui::GetContentRegionAvail().x >= buttonWidth) ImGui::SameLine();
    if (ImGui::Button(labels.second)) trace.Mark(FlightTrace::Event::Returned);
    ImGui::EndDisabled();
    ImGui::Text("Marks %zu / %zu   Rejected %zu", view.marks, FlightTrace::MarkCapacity, view.summary.rejected);
    if (!view.count) return;

    const auto& s = view.last;
    SceneStatus(view);
    if (view.summary.sceneryPieces) {
        static LayoutLog sceneryLayout;
        sceneryLayout.Observe("Features/FlightTrace/Scenery", ImGui::CalcTextSize("Camera preview   Group 255").x);
        ImGui::TextWrapped("Camera preview   Group %u", view.summary.sceneryGroup);
        if (s.sceneryMask) ImGui::TextWrapped("In view or held   %u / %u pieces",
            unsigned(std::popcount(*s.sceneryMask)), view.summary.sceneryPieces);
        else ImGui::TextWrapped("No matching map and camera data.");
        ImGui::TextWrapped("Map changes apply at launch. Preview only.");
    }
    if (view.marks) {
        static LayoutLog compareLayout;
        compareLayout.Observe("Features/FlightTrace/Reference", ImGui::CalcTextSize("Hold reference at mark 256").x + ImGui::GetFrameHeight());
        const auto& last = Flight::topics[unsigned(view.lastMark.topic)];
        ImGui::TextWrapped("Last mark #%zu  %s  sample %zu", view.marks,
            view.lastMark.event == FlightTrace::Event::Missing ? last.firstEvent : last.secondEvent, view.lastMark.sample);
        ImGui::TextDisabled("Marked at %.3f s", view.lastMark.seconds);
        bool pin = view.pinned;
        ImGui::BeginDisabled(!view.capturing);
        if (ImGui::Checkbox("Hold reference", &pin)) trace.PinReference(pin);
        Tooltip("Keep comparing against this mark as you add more. The camera stays under your control.");
        ImGui::EndDisabled();
        ImGui::Text("Change from #%u   Freeze %s", view.reference, view.change.freezeChanged ? "changed" : "same");
        auto delta = [](const char* name, std::optional<float> value, const char* unit) {
            if (value) ImGui::Text("%s  %+.3f %s", name, *value, unit);
            else ImGui::TextDisabled("%s  unavailable", name);
        };
        delta("Camera displacement", view.change.position, "m");
        if (!view.change.position) ImGui::TextDisabled("Origin uncertain. Check landmarks.");
        delta("View rotation", view.change.angleDegrees, "deg");
        delta("FOV", view.change.fovDegrees, "deg");
        delta("Far plane", view.change.farPlane, "m");
        delta("Player distance", view.change.distance, "m");
    }

    ImGui::SeparatorText("Flight sample");
    ImGui::Text("Sample %zu   %.3f s", view.count - 1, s.seconds);
    if (s.distance) ImGui::Text("Separation   XZ %.2f m   3D %.2f m", *s.horizontal, *s.distance);
    else ImGui::TextDisabled("Separation unavailable");
    if (view.summary.peakDistance) ImGui::Text("Peak   XZ %.2f m   3D %.2f m",
        *view.summary.peakHorizontal, *view.summary.peakDistance);
    auto block = [](const char* label, std::optional<Flight::Block> b) {
        if (b) ImGui::Text("%s  m%02u_%02u_%02u_%02u", label, unsigned(b->area), unsigned(b->x),
            unsigned(b->z), unsigned(b->variant));
        else ImGui::TextDisabled("%s  unavailable", label);
    };
    block("Player block (read)", s.playerBlock);
    static LayoutLog mapLayout;
    mapLayout.Observe("Features/FlightTrace/Map", ImGui::CalcTextSize("Camera in player block (estimate)").x);
    if (const auto pos = s.CameraInPlayerBlock()) {
        ImGui::TextWrapped("Camera in player block (estimate)   X %.2f   Y %.2f   Z %.2f m", pos->x, pos->y, pos->z);
        ImGui::TextWrapped("Origin segment %u   Check landmarks after a change.", s.segment);
    }
    if (s.mapStatus != Flight::MapStatus::Haligtree && s.mapStatus != Flight::MapStatus::Dungeon)
        block("Camera tile (estimate)", s.cameraTile);
    if (const auto d = s.CameraTileOffset()) {
        ImGui::TextWrapped("Tile offset   X %+d   Z %+d   Peak absolute X %d   Z %d",
            d->x, d->z, view.summary.maxTileX, view.summary.maxTileZ);
    }
    ImGui::TextDisabled("Map: %s   Read failures: %zu", Flight::StatusName(s.mapStatus), view.summary.readFailures);
    Tooltip("Estimates use the current player frame. Loaded geometry and active draw groups remain unknown.");
}
}
