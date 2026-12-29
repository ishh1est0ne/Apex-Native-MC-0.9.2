#include "ui/Animation.h"

#include <algorithm>
#include <cmath>

namespace mcl::ui {

void Animator::BeginFrame(float deltaTime) {
    dt_ = std::clamp(deltaTime, 0.0001f, 0.1f);
}

float Animator::Clamp01(float v) {
    return std::clamp(v, 0.0f, 1.0f);
}

float Animator::EaseOutCubic(float t) {
    const float x = 1.0f - Clamp01(t);
    return 1.0f - x * x * x;
}

ImVec4 Animator::LerpColor(const ImVec4& a, const ImVec4& b, float t) {
    const float k = Clamp01(t);
    return ImVec4(
        a.x + (b.x - a.x) * k,
        a.y + (b.y - a.y) * k,
        a.z + (b.z - a.z) * k,
        a.w + (b.w - a.w) * k);
}

float Animator::Float(ImGuiID id, float target, float speed, float initial) {
    auto it = floats_.find(id);
    if (it == floats_.end()) {
        floats_[id] = initial;
        return initial;
    }
    const float factor = 1.0f - std::exp(-speed * dt_);
    it->second += (target - it->second) * factor;
    if (std::fabs(target - it->second) < 0.0005f) {
        it->second = target;
    }
    return it->second;
}

void Animator::SetFloat(ImGuiID id, float value) {
    floats_[id] = value;
}

ImVec4 Animator::Color(ImGuiID id, const ImVec4& target, float speed) {
    auto it = colors_.find(id);
    if (it == colors_.end()) {
        colors_[id] = target;
        return target;
    }
    const float factor = 1.0f - std::exp(-speed * dt_);
    it->second = LerpColor(it->second, target, factor);
    return it->second;
}

} // namespace mcl::ui
