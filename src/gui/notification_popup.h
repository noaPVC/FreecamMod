#pragma once
#include <format>
#include <mutex>
#include <optional>
#include "core/free_camera.h"
#include "gui/helpers.h"
#include "imgui.h"

class NotificationPopUp {
    struct Notice {
        std::string header, message;
        float time{}, fade{};
    };
    static inline std::mutex pendingMutex;
    static inline std::optional<Notice> pending;
    static inline float timeLeft = 0.0f;
    static inline float duration = 0.0f;

    static inline float fadeTime = 0.0f;

    static inline std::string header{};
    static inline std::string message{};

    static inline const float PADDING = 20.0f;
public:
    static std::string FreezeMessage(const FreeCamera::FreezeNotice& notice, std::string_view key) {
        const auto& state = notice.state;
        if (!state.HasTarget()) return std::format("{} has no freeze target", key);
        if (state.HasRequest()) return std::format("Pause requested for {}  |  {} to resume", state.Target(), key);
        if (notice.cycle) return std::format("{} will pause {}", key, state.Target());
        return std::format("Resume requested  |  {} to pause {}", key, state.Target());
    }

    static void Notify(std::string head, std::string msg, float time = 1.5f, float fade = 0.3f) {
        std::lock_guard lock(pendingMutex);
        pending = Notice{std::move(head), std::move(msg), time, fade};
    }

    static void Render(bool enabled, bool showFreeze) {
        bool firstFrame = false;
        {
            std::lock_guard lock(pendingMutex);
            if (pending) {
                firstFrame = true;
                header = std::move(pending->header);
                message = std::move(pending->message);
                duration = timeLeft = pending->time + pending->fade;
                fadeTime = pending->fade;
                pending.reset();
            }
        }
        if (!enabled || (header == "Freeze" && !showFreeze)) timeLeft = 0;
        if (timeLeft <= 0) return;

        timeLeft -= ImGui::GetIO().DeltaTime;

        float alpha = 1.0f;
        if (timeLeft < fadeTime) {
            alpha = std::clamp(timeLeft / fadeTime, 0.0f, 1.0f);
        }

        ImGuiIO& io = ImGui::GetIO();
        ImGuiWindowFlags window_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImVec2 work_pos = viewport->WorkPos;
        ImGui::SetNextWindowPos(ImVec2(work_pos.x + PADDING, work_pos.y + PADDING), ImGuiCond_Always);
        ImGui::SetNextWindowViewport(viewport->ID);
        window_flags |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs;

        bool p_open = true;
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
        if (ImGui::Begin(header.c_str(), &p_open, window_flags)) {
            // Auto-resize uses the previous frame's content bounds.
            if (header == "Freeze" && !firstFrame) {
                static ImHelpers::LayoutLog layout;
                layout.Observe("Notification/Freeze", ImGui::CalcTextSize(message.c_str()).x);
            }
            ImGui::TextUnformatted(message.c_str());

            // Notification progress bar
/*            {
                ImDrawList* drawList = ImGui::GetWindowDrawList();

                ImVec2 pos = ImGui::GetWindowPos();
                ImVec2 size = ImGui::GetWindowSize();

                float t = std::clamp((timeLeft - fadeTime) / (duration - fadeTime), 0.0f, 1.0f);

                float barHeight = 3.0f;
                float y = pos.y + size.y - barHeight;

                float rounding = ImGui::GetStyle().WindowRounding;

                drawList->AddRectFilled(
                    ImVec2(pos.x, y),
                    ImVec2(pos.x + size.x * t, y + barHeight),
                    IM_COL32(83, 207, 81, 255),
                    rounding,
                    ImDrawFlags_RoundCornersBottom
                );
            }*/
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
};
