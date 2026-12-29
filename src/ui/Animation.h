#pragma once

#include <imgui.h>

#include <unordered_map>

namespace mcl::ui {

class Animator {
public:
    void BeginFrame(float deltaTime);

    float Float(ImGuiID id, float target, float speed = 12.0f, float initial = 0.0f);
    void SetFloat(ImGuiID id, float value);

    ImVec4 Color(ImGuiID id, const ImVec4& target, float speed = 14.0f);

    static float EaseOutCubic(float t);
    static float Clamp01(float v);
    static ImVec4 LerpColor(const ImVec4& a, const ImVec4& b, float t);

private:
    float dt_ = 1.0f / 60.0f;
    std::unordered_map<ImGuiID, float> floats_;
    std::unordered_map<ImGuiID, ImVec4> colors_;
};

} // namespace mcl::ui
