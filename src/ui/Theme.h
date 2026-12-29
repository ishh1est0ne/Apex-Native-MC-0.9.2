#pragma once

#include "ui/TextureLoader.h"

#include <imgui.h>

#include <string>
#include <vector>

namespace mcl::ui {

enum class CardSurfaceStyle {
    Solid,
    FrostedGlass,
    WindowsAcrylic,
    GhostOutline
};

struct ThemeConfig {
    std::string id;
    std::string name;
    bool isDark = true;
    bool isShowcase = false;
    bool isIndustrial = false;
    std::string backgroundAsset; // relative to assets/themes/ (empty for Base themes)
    std::string settingsBgAsset; // relative to assets/backgrounds/

    // Showcase effect toggles (per themes_info.md)
    bool enableGlass = false;
    bool enableGlow = false;
    bool enableAnimations = false;
    bool frostedButtons = false;
    CardSurfaceStyle cardSurface = CardSurfaceStyle::Solid;
    CardSurfaceStyle buttonSurface = CardSurfaceStyle::Solid;

    // Color palette (adaptive per artwork for Showcase themes)
    ImVec4 windowBg;
    ImVec4 sidebarBg;
    ImVec4 cardBg;
    ImVec4 cardHoverBg;
    ImVec4 frameBg;
    ImVec4 frameHoverBg;
    ImVec4 border;
    ImVec4 borderAccent;
    ImVec4 gridLine;

    ImVec4 accentPrimary;
    ImVec4 accentSecondary;
    ImVec4 accentGlow;

    ImVec4 textPrimary;
    ImVec4 textSecondary;
    ImVec4 textMuted;
    ImVec4 textAccent; // Thematic colored headline/stat text

    ImVec4 statusReady;
    ImVec4 statusSyncing;
    ImVec4 statusWarning;
    ImVec4 statusError;

    float windowRounding = 14.0f;
    float childRounding = 12.0f;
    float frameRounding = 8.0f;
    float playBtnRounding = 12.0f;
    float grabRounding = 8.0f;
};

const std::vector<ThemeConfig>& GetAllThemes();
const ThemeConfig& FindThemeById(const std::string& id);
void ApplyTheme(const ThemeConfig& t);
ImU32 ToCol32(const ImVec4& c, float alphaMult = 1.0f);

// Showcase & Base visual rendering helpers
void DrawShowcaseHeroBackground(ImDrawList* dl, const Texture& tex,
                                const ImVec2& min, const ImVec2& max, const ThemeConfig& t);
void DrawBackgroundDecor(ImDrawList* dl, const ImVec2& min, const ImVec2& max, const ThemeConfig& t);
void DrawRadialGlow(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                    const ImVec4& color, float spread, float rounding, float alphaMult = 1.0f);
void DrawGradientRect(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                      const ImVec4& colLeft, const ImVec4& colRight, float rounding, float alphaMult = 1.0f);
void DrawShimmerBar(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                    float fraction, const ImVec4& colL, const ImVec4& colR,
                    float rounding, float timeSec, bool shimmer);
void DrawThemedSurface(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                       CardSurfaceStyle surface, const ThemeConfig& t,
                       bool hovered, bool accentBorder, float rounding);
void DrawCornerBrackets(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                        ImU32 color, float length = 12.0f, float thickness = 2.0f);
void DrawRingGauge(ImDrawList* dl, const ImVec2& center, float radius, float thickness,
                   float fraction, const ImVec4& colStart, const ImVec4& colEnd, const ImVec4& bgCol);
void DrawSegmentedBar(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                      float fraction, const ImVec4& colActive, const ImVec4& colBg, int segments = 16);
void DrawSmoothAreaChart(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                         const std::vector<float>& values,
                         const ImVec4& lineCol, const ImVec4& fillCol, const ImVec4& gridCol,
                         const ImVec2& mousePos = ImVec2(-1, -1), int* outHoveredIdx = nullptr);

// Crisp 1:1 square pixel-snapped vector icons
void DrawIconPlay(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);
void DrawIconStop(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);
void DrawIconFolder(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);
void DrawIconFile(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);
void DrawIconCrash(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);
void DrawIconSettings(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);
void DrawIconGlobe(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);
void DrawIconCube(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);
void DrawIconPlus(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);
void DrawIconImport(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);
void DrawIconEdit(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);
void DrawIconTrash(ImDrawList* dl, const ImVec2& center, float size, ImU32 color);

} // namespace mcl::ui
