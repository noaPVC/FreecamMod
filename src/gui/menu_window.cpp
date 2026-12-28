#include "gui/menu_window.h"

#include <format>
#include "shellapi.h"

#include "imgui.h"

#include "build_info.h"
#include "core/config/config.h"
#include "core/free_camera.h"
#include "core/features/speedhack.h"
#include "core/game_data_manager.h"
#include "gui/notification_popup.h"
#include "gui/helpers.h"
#include "gui/visibility_controls.h"
#include "gui/capture/capture_panel.h"
#include "gui/director_controls.h"
#include "hook/hook_manager.h"

namespace Layout {
    constexpr float ITEM_WIDTH = -150.0f;
    constexpr float BUTTON_WIDTH = 150.0f;
    constexpr float SMALL_BUTTON_WIDTH = 110.0f;

    inline void RightAlignNext(float buttonWidth) {
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - buttonWidth);
    }
}

namespace ImGui {
    static inline void BeginScrollableArea(const char* str_id) {
        ImGui::SetCursorPosX(0);

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ImGui::GetStyle().WindowPadding.x, 0));
        ImGui::BeginChild(str_id, ImVec2(ImGui::GetWindowWidth(), 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoBackground);
        ImGui::PopStyleVar();
    }

    static inline void EndScrollableArea() {
        ImGui::EndChild();
    }
}

void MenuWindow::Render() {
    if (!is_visible) return;

    const auto viewport = ImGui::GetMainViewport()->WorkSize;
    const float scale = ImGui::GetStyle().FontScaleDpi;
    ImGui::SetNextWindowSize({std::min(viewport.x,480*scale),std::min(viewport.y,520*scale)}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({std::min(viewport.x,320*scale),std::min(viewport.y,240*scale)},viewport);
    ImGui::Begin(std::format("Freecam {}", MOD_VERSION).c_str(), &is_visible, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    static ImHelpers::LayoutLog layout;
    layout.Observe("Menu/Navigation", 320*scale);
    if (ImGui::BeginTabBar("##tabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
        infoTab.Render();
        featuresTab.Render();
        sequencerTab.Render();
        configTab.Render();
        keyBindsTab.Render();
        logTab.Render();

        ImGui::EndTabBar();
    }

    ImGui::End();
}

void MenuWindow::InfoTab::Render() {
    if (ImGui::BeginTabItem("Info")) {
        ImGui::BeginScrollableArea("##info_content");

        const bool isFreecamEnabled = freeCamera.IsEnabled();
        GameData::Camera* activeCamera = freeCamera.GetCameraState();

        if (!activeCamera) {
            ImGui::Spacing();
            ImGui::TextDisabled("No active camera.");

            ImGui::Spacing();
            ImGui::SeparatorText("About");

            ImGui::BulletText("Freecam %s, commit: %s", MOD_VERSION, MOD_GIT_HASH);
            ImGui::BulletText("Build date: %s", __DATE__);
            
            ImGui::BulletText("Wiki & docs: ");
            ImGui::SameLine(0, 0);
            ImGui::TextLinkOpenURL("https://github.com/Logersnamed/FreecamMod/wiki ");

            ImGui::BulletText("Report a bug/feature: ");
            ImGui::SameLine(0, 0);
            ImGui::TextLinkOpenURL("https://github.com/Logersnamed/FreecamMod/issues");

            ImGui::Spacing();
            ImGui::SeparatorText("Quick Start");

            ImGui::BulletText("Toggle UI: [%s]", cfg.GetKeybindString(ActionType::ToggleMenu).c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("(?)");
            ImHelpers::Tooltip("Rebindable in config.ini");

            ImGui::BulletText("Toggle freecam: [%s]", cfg.GetKeybindString(ActionType::Toggle).c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("(?)");
            ImHelpers::Tooltip("Rebindable in config.ini");

            ImGui::BulletText("Move: [%s %s %s %s]", cfg.GetKeybindString(ActionType::MoveForward).c_str(), cfg.GetKeybindString(ActionType::MoveLeft).c_str(), cfg.GetKeybindString(ActionType::MoveBackward).c_str(), cfg.GetKeybindString(ActionType::MoveRight).c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("(?)");
            ImHelpers::Tooltip("Rebindable in config.ini");

            ImGui::BulletText("Move up / down: [%s] / [%s]", cfg.GetKeybindString(ActionType::MoveUp).c_str(), cfg.GetKeybindString(ActionType::MoveDown).c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("(?)");
            ImHelpers::Tooltip("Rebindable in config.ini");

            ImGui::BulletText("Tilt: [%s] / [%s]", cfg.GetKeybindString(ActionType::TiltLeft).c_str(), cfg.GetKeybindString(ActionType::TiltRight).c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("(?)");
            ImHelpers::Tooltip("Rebindable in config.ini");

            ImGui::TextDisabled("You can disable show_menu_on_startup via config/gui");

            ImGui::Spacing();
            ImGui::SeparatorText("Tabs");

            ImGui::BulletText("Features");
            ImGui::SameLine();
            ImGui::BeginDisabled();
            ImGui::TextWrapped("- controls freecam features: speedhack, change weather/daytime, etc.");
            ImGui::EndDisabled();

            ImGui::BulletText("Timeline");
            ImGui::SameLine();
            ImGui::BeginDisabled();
            ImGui::TextWrapped("- set keyframes for the camera and play back smooth camera paths.");
            ImGui::EndDisabled();

            ImGui::BulletText("Config");
            ImGui::SameLine();
            ImGui::BeginDisabled();
            ImGui::TextWrapped("- adjust mod settings. Changes are saved across restarts.");
            ImGui::EndDisabled();

            ImGui::Spacing();
            if (ImGui::Button("Open Config Folder", ImVec2(Layout::BUTTON_WIDTH, 0.0f))) {
                ::ShellExecuteW(NULL, L"open", cfg.GetConfigDirPath().c_str(), NULL, NULL, SW_SHOWNORMAL);
            }

            ImGui::EndScrollableArea();
            ImGui::EndTabItem();
            return;
        }

        {
            float centerOffset = (ImGui::GetFrameHeight() - ImGui::GetFontSize()) * 0.5f;
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + centerOffset);

            ImGui::PushStyleColor(ImGuiCol_Text, isFreecamEnabled
                ? ImVec4(0.4f, 0.9f, 0.4f, 1.0f)
                : ImVec4(0.9f, 0.4f, 0.4f, 1.0f));
            ImGui::Text(isFreecamEnabled ? "Freecam active" : "Freecam inactive");
            ImGui::PopStyleColor();

            const float toggleWidth = ImGui::CalcTextSize("Toggle Freecam").x + 2 * ImGui::GetStyle().FramePadding.x;
            static ImHelpers::LayoutLog layout;
            layout.Observe("Info/ToggleFreecam",toggleWidth);
            if (ImGui::GetWindowContentRegionMax().x > ImGui::GetItemRectSize().x + toggleWidth + 2*ImGui::GetStyle().ItemSpacing.x)
                Layout::RightAlignNext(toggleWidth);
            if (ImGui::Button("Toggle Freecam", ImVec2(toggleWidth, 0.0f)))
                freeCamera.Toggle();
        }

        ImGui::SeparatorText("Camera");
        ImGui::PushItemWidth(Layout::ITEM_WIDTH);
        ImGui::BeginDisabled(!isFreecamEnabled);

        auto pos = activeCamera->matrix.c3.xyz();
        if (ImGui::DragFloat3("Position", &pos.x, 0.1f, 0.0f, 0.0f, "%.2f")) {
            activeCamera->matrix.c3.x = pos.x;
            activeCamera->matrix.c3.y = pos.y;
            activeCamera->matrix.c3.z = pos.z;
        }
        ImGui::SliderFloat("FOV", &activeCamera->fov, freeCamera.GetMinFov(), freeCamera.GetMaxFov(), "%.2f rad");
        ImGui::DragFloat("Render Distance", &activeCamera->renderDistance, 10.0f, 0.0f, 0.0f, "%.0f m");

        float speed = freeCamera.GetSpeed();
        if (ImGui::DragFloat("Speed", &speed, 0.1f, 0.0f, 0.0f, "%.2f")) {
            freeCamera.SetSpeed(speed);
        }
		ImHelpers::TooltipWithShortcut("Adjust camera fly speed.", std::format("{} + Scroll", cfg.GetKeybindString(ActionType::ScrollCameraSpeedModifier).c_str()).c_str());
        ImGui::EndDisabled();

        ImGui::Spacing();
        ImGui::SeparatorText("Rotation (read-only)");
        constexpr float radToDeg = 57.29577951308232f;
        const auto rot = activeCamera->GetEuler();
        float pitch = rot.pitch * radToDeg;
        float yaw = rot.yaw * radToDeg;
        float roll = rot.roll * radToDeg;

        ImGui::BeginDisabled();
        ImGui::InputFloat("Pitch", &pitch, 0.0f, 0.0f, "%.2f°");
        ImGui::InputFloat("Yaw", &yaw, 0.0f, 0.0f, "%.2f°");
        ImGui::InputFloat("Roll", &roll, 0.0f, 0.0f, "%.2f°");
        ImGui::EndDisabled();
        static ImHelpers::LayoutLog rollLayout;
        rollLayout.Observe("Info/ResetRoll", ImGui::CalcTextSize("Reset roll only [CTRL + R]").x);
        if (const char* issue = cfg.ResetRollConflict())
            ImGui::TextWrapped("Roll reset disabled (%s)", issue);
        else
            ImGui::TextWrapped("Reset roll only [%s]", cfg.GetKeybindString(ActionType::ResetRoll).c_str());

        ImGui::PopItemWidth();
        ImGui::EndScrollableArea();
        ImGui::EndTabItem();
    }
}

MenuWindow::FeaturesTab::FeaturesTab(HookManager& hookManager, FreeCamera& freeCamera, Speedhack& speedhack, Config& cfg)
    : hookManager(hookManager), freeCamera(freeCamera), speedhack(speedhack), cfg(cfg),
    frameStepper(freeCamera.GetFrameStepper()), cameraStateMgr(freeCamera.GetCameraStateManager()),
    pathRecorder(freeCamera.GetPathRecorder()) {
}

void MenuWindow::FeaturesTab::RenderSpeedhack() {
    if (ImGui::CollapsingHeader("Speedhack")) {
        ImGui::PushItemWidth(Layout::ITEM_WIDTH);
        bool isFreecamOnly = speedhack.IsFreecamOnly();
        bool isAvailable = !isFreecamOnly || (isFreecamOnly && freeCamera.IsEnabled());
        ImGui::BeginDisabled(!isAvailable);
        if (ImGui::Button(speedhack.IsEnabled() ? "Disable" : "Enable", ImVec2(Layout::SMALL_BUTTON_WIDTH, 0.0f))) {
            speedhack.IsEnabled() ? speedhack.Disable() : speedhack.Enable();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (!isAvailable) {
                ImGui::SetTooltip(
                    "Disabled by config: features_work_only_in_freecam.speedhack\n"
                    "Enable this option or turn on freecam mode to unlock."
                );
            }
            else {
				ImHelpers::TooltipWithShortcut("Enable/disable speedhack.", std::format("{}", cfg.GetKeybindString(ActionType::ToggleSpeedhack).c_str()).c_str());
            }
        }
        ImGui::EndDisabled();

        float timeScale = speedhack.GetSpeedhackSpeed();
        if (ImGui::DragFloat("Speedhack speed", &timeScale, 0.001)) {
            speedhack.SetSpeed(timeScale);
        }
		ImHelpers::TooltipWithShortcut("Adjust speedhack speed.", std::format("{} + Scroll", cfg.GetKeybindString(ActionType::ScrollSpeedhackModifier).c_str()).c_str());

        float gameSpeed = speedhack.GetGameSpeed();
        ImGui::BeginDisabled();
        ImGui::DragFloat("Current game speed", &gameSpeed);
        ImGui::EndDisabled();

        ImGui::PopItemWidth();
        ImGui::Spacing();
    }
}

void MenuWindow::FeaturesTab::RenderFrameStepper() {
    if (ImGui::CollapsingHeader("Frame stepper")) {
        ImGui::PushItemWidth(Layout::ITEM_WIDTH);
        int framesToStep = frameStepper.GetFramesToStep();
        int step = frameStepper.GetStep();

        ImGui::BeginDisabled();
        ImGui::DragInt("Frames to step left", &framesToStep);
        ImGui::EndDisabled();

        const int MIN_FRAMES_TO_STOP_STEPPING = 15;
        ImGui::BeginDisabled(!freeCamera.IsEnabled());
        bool canStopStepping = framesToStep && step >= MIN_FRAMES_TO_STOP_STEPPING;
        if (ImGui::Button(canStopStepping ? "Stop stepping" : "Step frames", ImVec2(Layout::SMALL_BUTTON_WIDTH, 0.0f))) {
            canStopStepping ? freeCamera.CancelSteps() : freeCamera.StepFrames();
        }
		ImHelpers::TooltipWithShortcut("Step frames forward.", std::format("{}", cfg.GetKeybindString(ActionType::StepFrames).c_str()).c_str());
        ImGui::EndDisabled();

        if (ImGui::InputInt("Step", &step)) {
            frameStepper.SetStepFromUI(step);
            IConVar::anyChangeByUi = true;
        }
        ImGui::PopItemWidth();
        ImGui::Spacing();
    }
}

void MenuWindow::FeaturesTab::RenderCycleWeatherTime() {
    if (ImGui::CollapsingHeader("Cycle Weather Time")) {
        ImGui::PushItemWidth(Layout::ITEM_WIDTH);
        auto& cave = hookManager.GetDaytimeUpdateCave();
        bool isFreecamOnly = cave.IsFreecamOnly();
        bool isAvailable = !isFreecamOnly || (isFreecamOnly && freeCamera.IsEnabled());
        ImGui::BeginDisabled(!isAvailable);
        if (ImGui::Button(cave.IsCycleWeatherTime() ? "Stop Cycling" : "Cycle", ImVec2(Layout::SMALL_BUTTON_WIDTH, 0.0f))) {
            cave.ToggleCycleWeatherTime("menu");
            NotificationPopUp::Notify("Info", cave.IsCycleWeatherTime() ? "Started cycling" : "Stoped cycling");
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (!isAvailable) {
                ImGui::SetTooltip(
                    "Disabled by config: features_work_only_in_freecam.cycle_weather_time\n"
                    "Enable this option or turn on freecam mode to unlock."
                );
            }
            else {
				ImHelpers::TooltipWithShortcut("Start/stop cycling weather and time.", std::format("{}", cfg.GetKeybindString(ActionType::CycleWeatherTime).c_str()).c_str());
            }
        }
        ImGui::EndDisabled();

        auto day = cave.ObserveDay();
        if (day.available) {
            if (ImGui::DragInt("Cycle speed", &day.step, 1000)) cave.SetCycleSpeed(day.step);
            if (ImGui::IsItemDeactivatedAfterEdit())
                LOG_INFO("lighting.speed source=menu step_raw=%d", day.step);
        }
        ImGui::PopItemWidth();
        ImGui::Spacing();
    }

}

void MenuWindow::FeaturesTab::RenderCameraStateManager() {
    if (ImGui::CollapsingHeader("Camera State Manager")) {
        ImGui::PushItemWidth(Layout::ITEM_WIDTH);
        ImGui::BeginDisabled(!freeCamera.IsEnabled());
        {
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                if (!freeCamera.IsEnabled()) {
                    ImGui::SetTooltip("Camera State Manager works only when free camera enabled.");
                }
            }

            float interpTime = cameraStateMgr.GetInterpolationTime();
            if (ImGui::DragFloat("Interpolation Time", &interpTime, 0.01, 0.0f)) {
                cameraStateMgr.SetInterpolationTimeFromUI(interpTime);
            }

            ImGui::Text("States order: ");
            Input::ReleasedNumkeys order = cameraStateMgr.GetSlotOrder();
            for (auto k : order) {
                ImGui::SameLine();
                ImGui::Text("%d", k);
            }

            float time = cameraStateMgr.GetTime();
            ImGui::BeginDisabled();
            ImGui::DragFloat("Time", &time);
            ImGui::EndDisabled();

            int interval = cameraStateMgr.GetInterval();
            ImGui::BeginDisabled();
            ImGui::DragInt("Interval", &interval);
            ImGui::EndDisabled();

            ImGui::PopItemWidth();
            ImGui::Spacing();
        }
        ImGui::EndDisabled();
    }
}

void MenuWindow::FeaturesTab::RenderPathRecorder() {
    if (ImGui::CollapsingHeader("Path recorder")) {
        ImGui::PushItemWidth(Layout::ITEM_WIDTH);
        ImGui::BeginDisabled(!freeCamera.IsEnabled());
        {
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                if (!freeCamera.IsEnabled()) {
                    ImGui::SetTooltip("Path Recorder works only when free camera enabled.");
                }
            }

            int framesRecorded = pathRecorder.GetFramesRecorded();
            ImGui::BeginDisabled();
            ImGui::DragInt("Frames Recorded", &framesRecorded);
            ImGui::EndDisabled();

            //ImGui::SameLine();

            if (ImGui::Button(pathRecorder.IsRecording() ? "Stop Recording" : "Start Recording", ImVec2(Layout::BUTTON_WIDTH, 0.0f))) {
                pathRecorder.IsRecording() ? pathRecorder.EndRecord("menu") : pathRecorder.StartRecord("menu");
            }
			ImHelpers::TooltipWithShortcut("Start/stop recording camera path.", std::format("{}", cfg.GetKeybindString(ActionType::StartEndRecording).c_str()).c_str());

            int framesPlayed = pathRecorder.GetFramesPlayed();
            ImGui::BeginDisabled();
            ImGui::DragInt("Frames Played", &framesPlayed);
            ImGui::EndDisabled();

            //ImGui::SameLine();

            ImGui::BeginDisabled(framesRecorded < 1);
            if (ImGui::Button(pathRecorder.IsPlaying() ? "Stop Playing" : "Start Playing", ImVec2(Layout::BUTTON_WIDTH, 0.0f))) {
                pathRecorder.IsPlaying() ? pathRecorder.EndPlay("menu") : pathRecorder.StartPlay("menu");
            }
			ImHelpers::TooltipWithShortcut("Start/stop playing recorded camera path.", std::format("{}", cfg.GetKeybindString(ActionType::StartEndPlayingRecording).c_str()).c_str());
            ImGui::EndDisabled();

            ImGui::PopItemWidth();
            ImGui::Spacing();
        }
        ImGui::EndDisabled();
    }
}

void MenuWindow::FeaturesTab::RenderFlightTrace() {
    if (!ImGui::CollapsingHeader("Flight trace")) return;
    static ImHelpers::LayoutLog layout;
    layout.Observe("Features/FlightTrace", ImGui::GetFontSize() * 18);
    ImGui::TextWrapped("Select a marker type below. Stop and export before replacing the current trace.");
    auto& trace = freeCamera.GetFlightTrace();
    const auto view = trace.GetSnapshot();
    static bool measure = false;
    if (!view.capturing && !view.exporting) ImHelpers::CenterControl(measure);
    ImGui::BeginDisabled(view.exporting || (!view.capturing && !freeCamera.IsEnabled()));
    if (view.capturing) {
        if (ImGui::Button("Stop trace")) trace.Stop();
    } else {
        if (ImGui::Button(view.count ? "Start new trace" : "Start trace")) trace.Start(measure);
        ImHelpers::Tooltip("Requires freecam. A new trace replaces the previous in-memory capture.");
    }
    ImGui::EndDisabled();
    if (ImGui::GetContentRegionAvail().x > ImGui::GetFontSize() * 16) ImGui::SameLine();
    ImGui::BeginDisabled(!view.count || view.capturing || view.exporting);
    if (ImGui::Button("Export CSV")) trace.RequestExport();
    ImHelpers::Tooltip("Save a new flight-####.csv in the Freecam config folder.");
    ImGui::EndDisabled();

    const char* status = view.capturing ? "Recording" : view.count == FlightTrace::Capacity ? "Full" : "Stopped";
    ImGui::Text("%s  %zu / %zu   Dropped %zu", status, view.count, FlightTrace::Capacity, view.dropped);
    if (view.exporting) ImGui::TextDisabled("Exporting...");
    if (!view.message.empty()) ImGui::TextWrapped("%s", view.message.c_str());
    ImHelpers::VisibilityControls(trace, view, cfg.GetKeybindString(ActionType::MarkVisibility).c_str(), cfg.MarkConflict());
    if (!view.count) return;
    const auto& s = view.last;
    auto position = [](const char* label, const std::optional<float3>& p) {
        if (p) ImGui::Text("%s  %.2f  %.2f  %.2f", label, p->x, p->y, p->z);
        else ImGui::TextDisabled("%s  unavailable", label);
    };
    position("Camera (Havok m)", s.camera);
    position("Player (Havok m)", s.player);
    position("Forward", s.forward);
    position("Up", s.up);
    if (s.fovRadians) ImGui::Text("FOV %.4f rad", *s.fovRadians);
    else ImGui::TextDisabled("FOV unavailable");
    if (ImGui::GetContentRegionAvail().x > ImGui::GetFontSize() * 20) ImGui::SameLine();
    if (s.farPlane) ImGui::Text("Far plane %.1f", *s.farPlane);
    else ImGui::TextDisabled("Far plane unavailable");
    const auto& f = s.flags;
    ImGui::Text("Lock %d   Frozen: game %d  player %d  entities %d",
        f.locked, f.gameFrozen, f.playerFrozen, f.entitiesFrozen);
    ImGui::Text("Timeline %d   Record %d   Replay %d   Slots %d",
        f.timeline, f.recording, f.replay, f.interpolating);
}

void MenuWindow::FeaturesTab::Render() {
    if (ImGui::BeginTabItem("Features")) {
        ImGui::BeginScrollableArea("##features_content");

        static ImHelpers::LayoutLog layout;
        layout.Observe("Features/MovementLock+Recorder", ImGui::CalcTextSize("Lock manual movement   [NUM1]").x + ImGui::GetFrameHeight());
        bool locked = freeCamera.IsMovementLocked();
        ImGui::BeginDisabled(!freeCamera.IsEnabled());
        if (ImGui::Checkbox("Lock manual movement", &locked)) freeCamera.SetMovementLocked(locked, "menu");
        ImHelpers::Tooltip("Hold the camera still. Playback, edits and frame stepping stay available.");
        ImGui::EndDisabled();
        if (const char* issue = cfg.MovementLockConflict()) {
            ImGui::TextWrapped("Lock shortcut disabled (%s)", issue);
        } else {
            if (ImGui::GetContentRegionAvail().x > ImGui::GetFontSize() * 16) ImGui::SameLine();
            ImGui::TextDisabled("[%s]", cfg.GetKeybindString(ActionType::ToggleMovementLock).c_str());
        }
        ImGui::PushTextWrapPos(0);
        static ImHelpers::LayoutLog freezeLayout;
        freezeLayout.Observe("Features/FreezeTarget+Input", ImGui::CalcTextSize("[P] Freeze enemies & NPCs   [CTRL + P] Cycle").x);
        const auto freeze = freeCamera.GetFreezeStatus();
        ImGui::TextWrapped("[%s] Freeze %s  |  Requested: %s", cfg.GetKeybindString(ActionType::ToggleFreeze).c_str(),
            freeze.Target(), freeze.HasRequest() ? "yes" : "no");
        ImHelpers::Tooltip("Shows the mod's request. Check the game to confirm the effect.");
        if (const char* issue = cfg.CycleFreezeConflict())
            ImGui::TextWrapped("Cycle shortcut disabled (%s)", issue);
        else
            ImGui::TextDisabled("[%s] Cycle target", cfg.GetKeybindString(ActionType::CycleFreezeTarget).c_str());
        if (locked) ImGui::TextWrapped("Movement locked. Uncheck to fly. Timeline playback still works.");
        if (Input::TimelineOwnsInput())
            ImGui::TextWrapped("Timeline has input. Hold right mouse over the game or hide the menu [%s].",
                cfg.GetKeybindString(ActionType::ToggleMenu).c_str());
        if (!freeze.HasTarget()) ImGui::TextWrapped("Choose a freeze target with the cycle shortcut or in Config > freecam.");
        RenderFlightTrace();
        ImGui::PopTextWrapPos();
        ImHelpers::MotionPanel(freeCamera);
        CaptureSize::control.Draw();
        RenderSpeedhack();
        RenderCycleWeatherTime();
        RenderFrameStepper();
        RenderCameraStateManager();
        RenderPathRecorder();

        ImGui::EndScrollableArea();
        ImGui::EndTabItem();
    }
}

template<typename T>
void MenuWindow::SequencerTab::DrawCombo(const char* label, Track<T>& track) {
    static const char* InterpolationTypeNames[] = { "Linear", "Catmull-Rom" };
    static const int count = IM_COUNTOF(InterpolationTypeNames);
    int current = (int)track.GetInterpolationType();
    ImGui::Combo(label, &current, InterpolationTypeNames, count);
    track.SetInterpolationType((InterpolationType)current);
}

void MenuWindow::SequencerTab::Render() {
    if (ImGui::BeginTabItem("Sequencer")) {
        ImGui::BeginScrollableArea("##sequencer_content");

        bool isVisible = timelineWindow.IsVisible();
        if (ImGui::Checkbox("Show timeline", &isVisible)) {
            timelineWindow.SetVisibility(isVisible);
        }

        float max_time = timeline.GetMaxTime();
        if (ImGui::DragFloat("Timeline lenght", &max_time, 1, 16.0f, 3600.0f, "%.f sec")) {
            timeline.SetMaxTime(max_time);
        }

        ImGui::Spacing();
        ImGui::SeparatorText("Interpolation type");

        DrawCombo("FOV##interp", timeline.GetFovTrack());
        DrawCombo("Position##interp", timeline.GetPosTrack());
        DrawCombo("Rotation##interp", timeline.GetRotTrack());

        TimelineConfig& timeline_cfg = timelineWindow.GetConfig();

        ImGui::Spacing();
        ImGui::SeparatorText("Timeline");

        ImGui::DragInt("Pixels per Second", &timeline_cfg.pixels_per_second, 1, timeline_cfg.GetMinPixelsPerSecond(max_time), 1000);
        ImGui::DragInt("Sidebar Width", &timeline_cfg.sidebar_width, 1, 50, 1000);
        ImGui::DragInt("Track Height", &timeline_cfg.track_height, 1, 10, 200);

        ImGui::Checkbox("Enable Snap", &timeline_cfg.snap_enabled);
		ImHelpers::TooltipWithShortcut("Snap playhead/keyframes to grid when dragging", "Alt");

        ImGui::BeginDisabled(!timeline_cfg.snap_enabled);
        ImGui::DragInt("Snap Pixels", &timeline_cfg.snap_pixels, 1, 1, 100);
        ImGui::EndDisabled();

        ImGui::Spacing();
        ImGui::SeparatorText("Controls");
        ImGui::Text(std::format("[{}]", cfg.GetKeybindString(ActionType::TimelinePlayPause).c_str()).c_str()); ImGui::SameLine(); ImGui::TextDisabled("- Play/Pause"); ImGui::SameLine(); ImGui::TextDisabled("(?)"); ImHelpers::Tooltip("Rebindable in config.ini");
		ImGui::Text(std::format("[{}]", cfg.GetKeybindString(ActionType::TimelineAddAllKeyframes).c_str()).c_str()); ImGui::SameLine(); ImGui::TextDisabled("- Add all keyframes"); ImGui::SameLine(); ImGui::TextDisabled("(?)"); ImHelpers::Tooltip("Rebindable in config.ini");
		ImGui::Text(std::format("[{}]", cfg.GetKeybindString(ActionType::TimelineDeleteSelectedKeyframes).c_str()).c_str()); ImGui::SameLine(); ImGui::TextDisabled("- Delete selected keyframes"); ImGui::SameLine(); ImGui::TextDisabled("(?)"); ImHelpers::Tooltip("Rebindable in config.ini");
        ImGui::Text(std::format("[{}]", cfg.GetKeybindString(ActionType::TimelineSelectAllKeyframes).c_str()).c_str()); ImGui::SameLine(); ImGui::TextDisabled("- Select all keyframes"); ImGui::SameLine(); ImGui::TextDisabled("(?)"); ImHelpers::Tooltip("Rebindable in config.ini");
		ImGui::Text("[Ctrl + Scroll]"); ImGui::SameLine(); ImGui::TextDisabled("- Zoom timeline");
        ImGui::Text("[Shift + Scroll]"); ImGui::SameLine(); ImGui::TextDisabled("- Scroll timeline");
        ImGui::TextDisabled("Hold"); ImGui::SameLine(); ImGui::Text("[RMB]"); ImGui::SameLine(); ImGui::TextDisabled("in game area to look around");
        ImGui::TextDisabled("Hold"); ImGui::SameLine(); ImGui::Text("[Shift]"); ImGui::SameLine(); ImGui::TextDisabled("and click to select multiple keyframes");
		ImGui::TextDisabled("Hold"); ImGui::SameLine(); ImGui::Text("[Alt]"); ImGui::SameLine(); ImGui::TextDisabled("to disable playhead/keyframes snap to grid");

        ImGui::EndScrollableArea();
        ImGui::EndTabItem();
    }
}

void MenuWindow::ConfigTab::SortConVars() {
    if (!areSorted) {
        for (auto* conVar : IConVar::allConVars) {
            sortedConVars[conVar->GetSection()].push_back(conVar);
        }
        areSorted = true;
    }
}

void MenuWindow::ConfigTab::Render() {
    if (ImGui::BeginTabItem("Config")) {
        ImGui::BeginScrollableArea("##config_content");

        SortConVars();

        for (auto& [section, conVars] : sortedConVars) {
            ImGui::PushID(section.c_str());

            if (ImGui::CollapsingHeader(section.c_str())) {
                ImGui::PushItemWidth(Layout::ITEM_WIDTH);
                for (auto* conVar : conVars) {
                    ImGui::PushID(conVar->GetName());

                    bool isDefault = conVar->IsValueDefault();

                    // temp solution
                    if (std::string(conVar->GetName()) == "min_fov") {
                        auto* floatVar = dynamic_cast<ConVar<float>*>(conVar);
                        if (floatVar && *floatVar < 0.001f) {
                            isDefault = true;
                        }
                    }

                    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, !isDefault);
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                    if (ImGui::Button("*", ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()))) {
                        conVar->ResetFromUI();
                    }
                    ImGui::PopStyleColor();
                    ImGui::PopStyleColor();
                    ImGui::PopStyleColor();
                    ImGui::PopStyleVar();

                    if (!isDefault && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::SetTooltip("Reset to default");
                    }

                    ImGui::SameLine();

                    conVar->Render();
                    if (conVar->WasChangedByUI()) IConVar::anyChangeByUi = true;

                    ImGui::PopID();
                }
                ImGui::PopItemWidth();
            }

            ImGui::PopID();
        }

        ImGui::EndScrollableArea();
        ImGui::EndTabItem();
    }
}

void MenuWindow::KeyBindsTab::Render() {
    if (ImGui::BeginTabItem("Keybinds")) {
        ImGui::BeginScrollableArea("##keybinds_content");
        if (auto* controller = Input::GetInstance()) ImHelpers::GamepadPanel(cfg, *controller);
        ImGui::SeparatorText("Keyboard");
        ImGui::TextWrapped("Edit [keybinds] in config.ini and reload to change keyboard shortcuts.");
        ImGui::PushItemWidth(Layout::ITEM_WIDTH);

        auto& keybinds = cfg.GetKeybinds();

        static ImHelpers::LayoutLog shortcuts;
        shortcuts.Observe("Keybinds/ResetRoll+CycleFreezeTarget",
            Layout::BUTTON_WIDTH + ImGui::CalcTextSize(" cycle_freeze_target").x);
        for (auto& keybind : keybinds) {
            std::string keybindStr;
            if (!cfg.GetKeybindString(keybind, &keybindStr)) continue;
            const auto type = keybind.defaultAction.GetType();
            ImGui::PushID(keybind.name);
            ImGui::TextWrapped("[%s]  %s",keybindStr.empty() ? "Unbound" : keybindStr.c_str(),keybind.name);
            const char* issue = type == ActionType::ResetRoll ? cfg.ResetRollConflict() :
                type == ActionType::CycleFreezeTarget ? cfg.CycleFreezeConflict() :
                type == ActionType::MarkVisibility ? cfg.MarkConflict() : nullptr;
            if (issue) ImGui::TextWrapped("Disabled (%s)", issue);

            ImGui::PopID();
        }

        ImGui::PopItemWidth();
        ImGui::EndScrollableArea();
        ImGui::EndTabItem();
    }
}

void MenuWindow::LogTab::Render() {
    if (ImGui::BeginTabItem("Log")) {
        ImGui::BeginChild("##log_scroll", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar);

        const auto& lines = Logger::GetLogLines();

        ImGuiListClipper clipper;
        clipper.Begin((int)lines.size());

        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                ImGui::TextUnformatted(lines[i].c_str());
            }
        }

        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 10.0f)
            ImGui::SetScrollHereY(1.0f);

        ImGui::EndChild();
        ImGui::EndTabItem();
    }
}
