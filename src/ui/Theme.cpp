#include "ui/Theme.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace mcl::ui {

namespace {

ImVec4 Hex(unsigned int rgb, float a = 1.0f) {
    return ImVec4(
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        a);
}

ImVec2 Snap(const ImVec2& v) {
    return ImVec2(std::floor(v.x) + 0.5f, std::floor(v.y) + 0.5f);
}

std::vector<ThemeConfig> BuildThemesRegistry() {
    std::vector<ThemeConfig> list;

    // ═══════════════════════════════════════════════════════════
    //  BASE THEMES (flat, crisp, zero background images)
    // ═══════════════════════════════════════════════════════════

    // 1. Obsidian Dark
    {
        ThemeConfig t;
        t.id = "obsidian_dark";
        t.name = "Obsidian Dark";
        t.isDark = true;
        t.settingsBgAsset = "dark_settings.jpg";
        t.windowBg        = Hex(0x111116);
        t.sidebarBg       = Hex(0x15151E);
        t.cardBg          = Hex(0x1C1C26);
        t.cardHoverBg     = Hex(0x232331);
        t.frameBg         = Hex(0x262635);
        t.frameHoverBg    = Hex(0x313144);
        t.border          = Hex(0x343448);
        t.borderAccent    = Hex(0x6C5CE7, 0.80f);
        t.gridLine        = Hex(0x252538, 0.30f);
        t.accentPrimary   = Hex(0x6C5CE7);
        t.accentSecondary = Hex(0x4A90E2);
        t.accentGlow      = Hex(0x6C5CE7, 0.24f);
        t.textPrimary     = Hex(0xF5F6FA);
        t.textSecondary   = Hex(0xC2C5D9);
        t.textMuted       = Hex(0x9094AD);
        t.textAccent      = Hex(0x9E92FF);
        t.statusReady     = Hex(0x2ED573);
        t.statusSyncing   = Hex(0x4A90E2);
        t.statusWarning   = Hex(0xFFA502);
        t.statusError     = Hex(0xFF4757);
        t.windowRounding  = 14.0f;
        t.childRounding   = 12.0f;
        t.frameRounding   = 8.0f;
        t.playBtnRounding = 12.0f;
        t.grabRounding    = 8.0f;
        list.push_back(t);
    }

    // 2. Obsidian Light
    {
        ThemeConfig t;
        t.id = "obsidian_light";
        t.name = "Obsidian Light";
        t.isDark = false;
        t.settingsBgAsset = "light_settings.jpg";
        t.windowBg        = Hex(0xF2F4F9);
        t.sidebarBg       = Hex(0xFFFFFF);
        t.cardBg          = Hex(0xFFFFFF);
        t.cardHoverBg     = Hex(0xF3F6FD);
        t.frameBg         = Hex(0xE9EEF7);
        t.frameHoverBg    = Hex(0xDCE4F2);
        t.border          = Hex(0xCBD4E6);
        t.borderAccent    = Hex(0x5245E5, 0.78f);
        t.gridLine        = Hex(0xD8DFEE, 0.45f);
        t.accentPrimary   = Hex(0x5245E5);
        t.accentSecondary = Hex(0x2B7DE9);
        t.accentGlow      = Hex(0x5245E5, 0.18f);
        t.textPrimary     = Hex(0x14182B);
        t.textSecondary   = Hex(0x3E4663);
        t.textMuted       = Hex(0x646E8F);
        t.textAccent      = Hex(0x4338CA);
        t.statusReady     = Hex(0x16A34A);
        t.statusSyncing   = Hex(0x2B7DE9);
        t.statusWarning   = Hex(0xD97706);
        t.statusError     = Hex(0xE11D48);
        t.windowRounding  = 14.0f;
        t.childRounding   = 12.0f;
        t.frameRounding   = 8.0f;
        t.playBtnRounding = 12.0f;
        t.grabRounding    = 8.0f;
        list.push_back(t);
    }

    // 3. Industrial Dark
    {
        ThemeConfig t;
        t.id = "industrial_dark";
        t.name = "Industrial Dark";
        t.isDark = true;
        t.isIndustrial = true;
        t.settingsBgAsset = "dark_settings.jpg";
        t.windowBg        = Hex(0x0C0C0E);
        t.sidebarBg       = Hex(0x101014);
        t.cardBg          = Hex(0x15151A);
        t.cardHoverBg     = Hex(0x1E1E26);
        t.frameBg         = Hex(0x202028);
        t.frameHoverBg    = Hex(0x2C2C38);
        t.border          = Hex(0x2E2E3A);
        t.borderAccent    = Hex(0xFF1E56, 0.90f);
        t.gridLine        = Hex(0x191922, 0.92f);
        t.accentPrimary   = Hex(0xFF1E56);
        t.accentSecondary = Hex(0xFF537E);
        t.accentGlow      = Hex(0xFF1E56, 0.22f);
        t.textPrimary     = Hex(0xF0F0F4);
        t.textSecondary   = Hex(0xC2C2CE);
        t.textMuted       = Hex(0x8E8E9E);
        t.textAccent      = Hex(0xFF4572);
        t.statusReady     = Hex(0x00E676);
        t.statusSyncing   = Hex(0xEAEAEA);
        t.statusWarning   = Hex(0xFFB300);
        t.statusError     = Hex(0xFF1E56);
        t.windowRounding  = 4.0f;
        t.childRounding   = 4.0f;
        t.frameRounding   = 3.0f;
        t.playBtnRounding = 6.0f;
        t.grabRounding    = 2.0f;
        list.push_back(t);
    }

    // 4. Industrial Light
    {
        ThemeConfig t;
        t.id = "industrial_light";
        t.name = "Industrial Light";
        t.isDark = false;
        t.isIndustrial = true;
        t.settingsBgAsset = "light_settings.jpg";
        t.windowBg        = Hex(0xF4F4F6);
        t.sidebarBg       = Hex(0xFFFFFF);
        t.cardBg          = Hex(0xFFFFFF);
        t.cardHoverBg     = Hex(0xF8F8FA);
        t.frameBg         = Hex(0xECEEF2);
        t.frameHoverBg    = Hex(0xDFE2E8);
        t.border          = Hex(0xC8CCD6);
        t.borderAccent    = Hex(0xE11D48, 0.88f);
        t.gridLine        = Hex(0xD8DCE4, 0.72f);
        t.accentPrimary   = Hex(0xE11D48);
        t.accentSecondary = Hex(0x111827);
        t.accentGlow      = Hex(0xE11D48, 0.16f);
        t.textPrimary     = Hex(0x111218);
        t.textSecondary   = Hex(0x3A3D4D);
        t.textMuted       = Hex(0x616578);
        t.textAccent      = Hex(0xBE123C);
        t.statusReady     = Hex(0x16A34A);
        t.statusSyncing   = Hex(0x111827);
        t.statusWarning   = Hex(0xD97706);
        t.statusError     = Hex(0xE11D48);
        t.windowRounding  = 4.0f;
        t.childRounding   = 4.0f;
        t.frameRounding   = 3.0f;
        t.playBtnRounding = 6.0f;
        t.grabRounding    = 2.0f;
        list.push_back(t);
    }

    // ═══════════════════════════════════════════════════════════
    //  SHOWCASE THEMES (custom artwork + adaptive palette + glass + glow + motion)
    // ═══════════════════════════════════════════════════════════

    // 5. Go Beyond (Light — User 21:9 Wallpaper!)
    {
        ThemeConfig t;
        t.id = "go_beyond";
        t.name = "Go Beyond";
        t.isDark = false;
        t.isShowcase = true;
        t.backgroundAsset = "go_beyond.jpg";
        t.settingsBgAsset = "light_settings.jpg";
        t.enableGlass = true;
        t.enableGlow = true;
        t.enableAnimations = true;
        t.cardSurface = CardSurfaceStyle::FrostedGlass;
        t.buttonSurface = CardSurfaceStyle::WindowsAcrylic;
        t.windowBg        = Hex(0xF6F9FF);
        t.sidebarBg       = Hex(0xF4F8FF, 0.80f);
        t.cardBg          = Hex(0xFFFFFF, 0.72f);
        t.cardHoverBg     = Hex(0xEEF5FF, 0.86f);
        t.frameBg         = Hex(0xE6F0FF, 0.72f);
        t.frameHoverBg    = Hex(0xD2E5FF, 0.88f);
        t.border          = Hex(0xA8CEFA, 0.72f);
        t.borderAccent    = Hex(0x0E7BF5, 0.90f);
        t.gridLine        = Hex(0x9BC5F8, 0.35f);
        t.accentPrimary   = Hex(0x0E7BF5);
        t.accentSecondary = Hex(0xD91E96);
        t.accentGlow      = Hex(0x0E7BF5, 0.30f);
        t.textPrimary     = Hex(0x0A1628);
        t.textSecondary   = Hex(0x284066);
        t.textMuted       = Hex(0x4D658C);
        t.textAccent      = Hex(0x055CC9);
        t.statusReady     = Hex(0x059669);
        t.statusSyncing   = Hex(0x0E7BF5);
        t.statusWarning   = Hex(0xD97706);
        t.statusError     = Hex(0xE11D48);
        t.windowRounding  = 16.0f;
        t.childRounding   = 14.0f;
        t.frameRounding   = 10.0f;
        t.playBtnRounding = 14.0f;
        t.grabRounding    = 10.0f;
        list.push_back(t);
    }

    // 6. Aetheris (Light — Ultramarine Graphic Poster)
    {
        ThemeConfig t;
        t.id = "aetheris";
        t.name = "Aetheris";
        t.isDark = false;
        t.isShowcase = true;
        t.isIndustrial = true;
        t.backgroundAsset = "aetheris.jpg";
        t.settingsBgAsset = "light_settings.jpg";
        t.enableGlass = true;
        t.enableGlow = true;
        t.enableAnimations = true;
        t.frostedButtons = true;
        t.cardSurface = CardSurfaceStyle::FrostedGlass;
        t.buttonSurface = CardSurfaceStyle::GhostOutline;
        t.windowBg        = Hex(0xF1F2F7);
        t.sidebarBg       = Hex(0xEFF1F9, 0.84f);
        t.cardBg          = Hex(0xFFFFFF, 0.74f);
        t.cardHoverBg     = Hex(0xEAEEFF, 0.86f);
        t.frameBg         = Hex(0xE5E9FA, 0.50f);
        t.frameHoverBg    = Hex(0x162BF0, 0.14f);
        t.border          = Hex(0x162BF0, 0.35f);
        t.borderAccent    = Hex(0x162BF0, 0.92f);
        t.gridLine        = Hex(0xB8C2F0, 0.45f);
        t.accentPrimary   = Hex(0x162BF0);
        t.accentSecondary = Hex(0x4E62FF);
        t.accentGlow      = Hex(0x162BF0, 0.28f);
        t.textPrimary     = Hex(0x0B0F26);
        t.textSecondary   = Hex(0x283266);
        t.textMuted       = Hex(0x4E5888);
        t.textAccent      = Hex(0x1020D4);
        t.statusReady     = Hex(0x059669);
        t.statusSyncing   = Hex(0x162BF0);
        t.statusWarning   = Hex(0xD97706);
        t.statusError     = Hex(0xE11D48);
        t.windowRounding  = 8.0f;
        t.childRounding   = 6.0f;
        t.frameRounding   = 5.0f;
        t.playBtnRounding = 8.0f;
        t.grabRounding    = 5.0f;
        list.push_back(t);
    }

    // 7. Astral Evolution (Light — Split Cosmic Cobalt)
    {
        ThemeConfig t;
        t.id = "astral_evolution";
        t.name = "Astral Evolution";
        t.isDark = false;
        t.isShowcase = true;
        t.backgroundAsset = "astral_evolution.jpg";
        t.settingsBgAsset = "light_settings.jpg";
        t.enableGlass = true;
        t.enableGlow = true;
        t.enableAnimations = true;
        t.cardSurface = CardSurfaceStyle::WindowsAcrylic;
        t.buttonSurface = CardSurfaceStyle::WindowsAcrylic;
        t.windowBg        = Hex(0xEDF1FA);
        t.sidebarBg       = Hex(0x0E1630, 0.86f); // Harmonizes with dark left half of artwork!
        t.cardBg          = Hex(0xFFFFFF, 0.78f);
        t.cardHoverBg     = Hex(0xEEF3FF, 0.90f);
        t.frameBg         = Hex(0xE2EAFA, 0.72f);
        t.frameHoverBg    = Hex(0xCCD9F6, 0.88f);
        t.border          = Hex(0x2563EB, 0.38f);
        t.borderAccent    = Hex(0x1D4ED8, 0.92f);
        t.gridLine        = Hex(0x93B4F5, 0.35f);
        t.accentPrimary   = Hex(0x1D4ED8);
        t.accentSecondary = Hex(0x38BDF8);
        t.accentGlow      = Hex(0x1D4ED8, 0.32f);
        t.textPrimary     = Hex(0x0C1329);
        t.textSecondary   = Hex(0x2B3A61);
        t.textMuted       = Hex(0x4F628E);
        t.textAccent      = Hex(0x1D4ED8);
        t.statusReady     = Hex(0x059669);
        t.statusSyncing   = Hex(0x1D4ED8);
        t.statusWarning   = Hex(0xD97706);
        t.statusError     = Hex(0xE11D48);
        t.windowRounding  = 12.0f;
        t.childRounding   = 10.0f;
        t.frameRounding   = 7.0f;
        t.playBtnRounding = 12.0f;
        t.grabRounding    = 7.0f;
        list.push_back(t);
    }

    // 8. Crystal Existence (Light — Airy Sky Cerulean)
    {
        ThemeConfig t;
        t.id = "crystal_existence";
        t.name = "Crystal Existence";
        t.isDark = false;
        t.isShowcase = true;
        t.backgroundAsset = "crystal_existence.jpg";
        t.settingsBgAsset = "light_settings.jpg";
        t.enableGlass = true;
        t.enableGlow = true;
        t.enableAnimations = true;
        t.frostedButtons = true;
        t.cardSurface = CardSurfaceStyle::FrostedGlass;
        t.buttonSurface = CardSurfaceStyle::GhostOutline;
        t.windowBg        = Hex(0xF5FAFF);
        t.sidebarBg       = Hex(0xF2F8FF, 0.80f);
        t.cardBg          = Hex(0xFFFFFF, 0.70f);
        t.cardHoverBg     = Hex(0xEAF6FF, 0.86f);
        t.frameBg         = Hex(0xE2F2FF, 0.55f);
        t.frameHoverBg    = Hex(0x0284C7, 0.14f);
        t.border          = Hex(0x0284C7, 0.36f);
        t.borderAccent    = Hex(0x0284C7, 0.88f);
        t.gridLine        = Hex(0x93D5FA, 0.35f);
        t.accentPrimary   = Hex(0x0284C7);
        t.accentSecondary = Hex(0x38BDF8);
        t.accentGlow      = Hex(0x0EA5E9, 0.30f);
        t.textPrimary     = Hex(0x0A1F33);
        t.textSecondary   = Hex(0x1E4668);
        t.textMuted       = Hex(0x457094);
        t.textAccent      = Hex(0x0369A1);
        t.statusReady     = Hex(0x059669);
        t.statusSyncing   = Hex(0x0284C7);
        t.statusWarning   = Hex(0xD97706);
        t.statusError     = Hex(0xE11D48);
        t.windowRounding  = 12.0f;
        t.childRounding   = 10.0f;
        t.frameRounding   = 6.0f;
        t.playBtnRounding = 10.0f;
        t.grabRounding    = 6.0f;
        list.push_back(t);
    }

    // 9. Throw Your Memories (Light — Royal Blue & Violet)
    {
        ThemeConfig t;
        t.id = "throw_your_memories";
        t.name = "Throw Your Memories";
        t.isDark = false;
        t.isShowcase = true;
        t.backgroundAsset = "throw_your_memories.jpg";
        t.settingsBgAsset = "light_settings.jpg";
        t.enableGlass = true;
        t.enableGlow = true;
        t.enableAnimations = true;
        t.frostedButtons = true;
        t.cardSurface = CardSurfaceStyle::WindowsAcrylic;
        t.buttonSurface = CardSurfaceStyle::WindowsAcrylic;
        t.windowBg        = Hex(0xF1F3FF);
        t.sidebarBg       = Hex(0xEEF0FF, 0.82f);
        t.cardBg          = Hex(0xFFFFFF, 0.74f);
        t.cardHoverBg     = Hex(0xECEDFF, 0.88f);
        t.frameBg         = Hex(0xE4E7FF, 0.72f);
        t.frameHoverBg    = Hex(0xD0D5FF, 0.88f);
        t.border          = Hex(0x7C5CFF, 0.38f);
        t.borderAccent    = Hex(0x2946F5, 0.90f);
        t.gridLine        = Hex(0xB4BEFF, 0.35f);
        t.accentPrimary   = Hex(0x2946F5);
        t.accentSecondary = Hex(0x7C5CFF);
        t.accentGlow      = Hex(0x4F46E5, 0.30f);
        t.textPrimary     = Hex(0x101330);
        t.textSecondary   = Hex(0x313669);
        t.textMuted       = Hex(0x555B8E);
        t.textAccent      = Hex(0x4338CA);
        t.statusReady     = Hex(0x059669);
        t.statusSyncing   = Hex(0x2946F5);
        t.statusWarning   = Hex(0xD97706);
        t.statusError     = Hex(0xE11D48);
        t.windowRounding  = 16.0f;
        t.childRounding   = 14.0f;
        t.frameRounding   = 10.0f;
        t.playBtnRounding = 14.0f;
        t.grabRounding    = 10.0f;
        list.push_back(t);
    }

    // 10. Final Shot (Dark — Pitch Black + Electric Blue + Stark White Ghost UI)
    {
        ThemeConfig t;
        t.id = "final_shot";
        t.name = "Final Shot";
        t.isDark = true;
        t.isShowcase = true;
        t.isIndustrial = true;
        t.backgroundAsset = "final_shot.jpg";
        t.settingsBgAsset = "dark_settings.jpg";
        t.enableGlass = true;
        t.enableGlow = true;
        t.enableAnimations = true;
        t.frostedButtons = true;
        t.cardSurface = CardSurfaceStyle::GhostOutline;
        t.buttonSurface = CardSurfaceStyle::GhostOutline;
        t.windowBg        = Hex(0x06070B);
        t.sidebarBg       = Hex(0x080A12, 0.84f);
        t.cardBg          = Hex(0x0A0D18, 0.78f);
        t.cardHoverBg     = Hex(0x121A36, 0.72f);
        t.frameBg         = Hex(0x0F152B, 0.45f);
        t.frameHoverBg    = Hex(0x1E4BFF, 0.25f);
        t.border          = Hex(0x1E4BFF, 0.48f);
        t.borderAccent    = Hex(0x3B6CFF, 0.96f);
        t.gridLine        = Hex(0x1E4BFF, 0.16f);
        t.accentPrimary   = Hex(0x1E4BFF);
        t.accentSecondary = Hex(0x60A5FA);
        t.accentGlow      = Hex(0x1E4BFF, 0.36f);
        t.textPrimary     = Hex(0xFFFFFF);
        t.textSecondary   = Hex(0xCFD9F5);
        t.textMuted       = Hex(0x8FA3D4);
        t.textAccent      = Hex(0x6692FF);
        t.statusReady     = Hex(0x22C55E);
        t.statusSyncing   = Hex(0x60A5FA);
        t.statusWarning   = Hex(0xFBBF24);
        t.statusError     = Hex(0xFF2E63);
        t.windowRounding  = 6.0f;
        t.childRounding   = 6.0f;
        t.frameRounding   = 4.0f;
        t.playBtnRounding = 8.0f;
        t.grabRounding    = 4.0f;
        list.push_back(t);
    }

    // 11. Showdown Point (Dark — Sapphire & Electric Violet Acrylic Glass)
    {
        ThemeConfig t;
        t.id = "showdown_point";
        t.name = "Showdown Point";
        t.isDark = true;
        t.isShowcase = true;
        t.backgroundAsset = "showdown_point.jpg";
        t.settingsBgAsset = "dark_settings.jpg";
        t.enableGlass = true;
        t.enableGlow = true;
        t.enableAnimations = true;
        t.frostedButtons = true;
        t.cardSurface = CardSurfaceStyle::WindowsAcrylic;
        t.buttonSurface = CardSurfaceStyle::WindowsAcrylic;
        t.windowBg        = Hex(0x090C18);
        t.sidebarBg       = Hex(0x0B1022, 0.80f);
        t.cardBg          = Hex(0x0F1630, 0.80f);
        t.cardHoverBg     = Hex(0x18234A, 0.78f);
        t.frameBg         = Hex(0x1C2852, 0.62f);
        t.frameHoverBg    = Hex(0x2A3D78, 0.78f);
        t.border          = Hex(0x60A5FA, 0.42f);
        t.borderAccent    = Hex(0x8B5CF6, 0.90f);
        t.gridLine        = Hex(0x3B82F6, 0.16f);
        t.accentPrimary   = Hex(0x3B82F6);
        t.accentSecondary = Hex(0x8B5CF6);
        t.accentGlow      = Hex(0x6366F1, 0.34f);
        t.textPrimary     = Hex(0xF8FAFF);
        t.textSecondary   = Hex(0xD0DDFC);
        t.textMuted       = Hex(0x95AEE6);
        t.textAccent      = Hex(0x93C5FD);
        t.statusReady     = Hex(0x34D399);
        t.statusSyncing   = Hex(0x60A5FA);
        t.statusWarning   = Hex(0xFBBF24);
        t.statusError     = Hex(0xFB7185);
        t.windowRounding  = 14.0f;
        t.childRounding   = 12.0f;
        t.frameRounding   = 8.0f;
        t.playBtnRounding = 12.0f;
        t.grabRounding    = 8.0f;
        list.push_back(t);
    }

    // 12. Voiding Moon (Dark — Abyssal Lunar Cobalt Frosted Glass)
    {
        ThemeConfig t;
        t.id = "voiding_moon";
        t.name = "Voiding Moon";
        t.isDark = true;
        t.isShowcase = true;
        t.backgroundAsset = "voiding_moon.jpg";
        t.settingsBgAsset = "dark_settings.jpg";
        t.enableGlass = true;
        t.enableGlow = true;
        t.enableAnimations = true;
        t.frostedButtons = true;
        t.cardSurface = CardSurfaceStyle::FrostedGlass;
        t.buttonSurface = CardSurfaceStyle::GhostOutline;
        t.windowBg        = Hex(0x05060B);
        t.sidebarBg       = Hex(0x070912, 0.84f);
        t.cardBg          = Hex(0x0B0F1F, 0.82f);
        t.cardHoverBg     = Hex(0x131B36, 0.78f);
        t.frameBg         = Hex(0x121A33, 0.50f);
        t.frameHoverBg    = Hex(0x2554FF, 0.24f);
        t.border          = Hex(0x93B4F5, 0.32f);
        t.borderAccent    = Hex(0x2554FF, 0.92f);
        t.gridLine        = Hex(0x2554FF, 0.14f);
        t.accentPrimary   = Hex(0x2554FF);
        t.accentSecondary = Hex(0x93B4F5);
        t.accentGlow      = Hex(0x2554FF, 0.35f);
        t.textPrimary     = Hex(0xF0F4FC);
        t.textSecondary   = Hex(0xCBD6EE);
        t.textMuted       = Hex(0x8B9CC2);
        t.textAccent      = Hex(0x7DA2FF);
        t.statusReady     = Hex(0x2DD4BF);
        t.statusSyncing   = Hex(0x60A5FA);
        t.statusWarning   = Hex(0xFBBF24);
        t.statusError     = Hex(0xFF4757);
        t.windowRounding  = 12.0f;
        t.childRounding   = 10.0f;
        t.frameRounding   = 7.0f;
        t.playBtnRounding = 12.0f;
        t.grabRounding    = 7.0f;
        list.push_back(t);
    }

    return list;
}

} // namespace

const std::vector<ThemeConfig>& GetAllThemes() {
    static const std::vector<ThemeConfig> kThemes = BuildThemesRegistry();
    return kThemes;
}

const ThemeConfig& FindThemeById(const std::string& id) {
    const auto& all = GetAllThemes();
    for (const auto& t : all) {
        if (t.id == id) return t;
    }
    return all.front();
}

ImU32 ToCol32(const ImVec4& c, float alphaMult) {
    ImVec4 out = c;
    out.w = std::clamp(c.w * alphaMult, 0.0f, 1.0f);
    return ImGui::ColorConvertFloat4ToU32(out);
}

void ApplyTheme(const ThemeConfig& t) {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding    = t.windowRounding;
    s.ChildRounding     = t.childRounding;
    s.FrameRounding     = t.frameRounding;
    s.PopupRounding     = t.childRounding;
    s.ScrollbarRounding = t.frameRounding;
    s.GrabRounding      = t.grabRounding;
    s.TabRounding       = t.frameRounding;

    s.WindowBorderSize  = 0.0f;
    s.ChildBorderSize   = 1.0f;
    s.PopupBorderSize   = 1.0f;
    s.FrameBorderSize   = 1.0f;

    s.WindowPadding     = ImVec2(12.0f, 8.0f);
    s.FramePadding      = ImVec2(14.0f, 5.5f);
    s.ButtonTextAlign   = ImVec2(0.5f, 0.5f);
    s.ItemSpacing       = ImVec2(10.0f, 8.0f);
    s.ItemInnerSpacing  = ImVec2(8.0f, 5.0f);
    s.ScrollbarSize     = 10.0f;
    s.PopupRounding     = std::max(6.0f, t.frameRounding);

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text]                 = t.textPrimary;
    c[ImGuiCol_TextDisabled]         = t.textMuted;
    c[ImGuiCol_WindowBg]             = t.windowBg;
    c[ImGuiCol_ChildBg]              = t.cardBg;
    c[ImGuiCol_PopupBg]              = ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 0.98f);
    c[ImGuiCol_Border]               = t.border;
    c[ImGuiCol_BorderShadow]         = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg]              = t.frameBg;
    c[ImGuiCol_FrameBgHovered]       = t.frameHoverBg;
    c[ImGuiCol_FrameBgActive]        = t.frameHoverBg;
    c[ImGuiCol_TitleBg]              = t.sidebarBg;
    c[ImGuiCol_TitleBgActive]        = t.sidebarBg;
    c[ImGuiCol_TitleBgCollapsed]     = t.sidebarBg;
    c[ImGuiCol_ScrollbarBg]          = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab]        = t.isShowcase ? ImVec4(t.accentPrimary.x, t.accentPrimary.y, t.accentPrimary.z, 0.50f) : t.border;
    c[ImGuiCol_ScrollbarGrabHovered] = t.accentPrimary;
    c[ImGuiCol_ScrollbarGrabActive]  = t.accentSecondary;
    c[ImGuiCol_CheckMark]            = t.accentPrimary;
    c[ImGuiCol_SliderGrab]           = t.accentPrimary;
    c[ImGuiCol_SliderGrabActive]     = t.accentSecondary;
    if (t.frostedButtons) {
        c[ImGuiCol_Button]        = t.isDark
            ? ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 0.78f)
            : ImVec4(1.0f, 1.0f, 1.0f, 0.84f);
        c[ImGuiCol_ButtonHovered] = t.isDark
            ? ImVec4(t.cardHoverBg.x, t.cardHoverBg.y, t.cardHoverBg.z, 0.90f)
            : ImVec4(1.0f, 1.0f, 1.0f, 0.94f);
    } else {
        c[ImGuiCol_Button]        = t.frameBg;
        c[ImGuiCol_ButtonHovered] = t.frameHoverBg;
    }
    c[ImGuiCol_ButtonActive]      = t.accentPrimary;
    c[ImGuiCol_Header]               = ImVec4(t.accentPrimary.x, t.accentPrimary.y, t.accentPrimary.z, 0.22f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(t.accentPrimary.x, t.accentPrimary.y, t.accentPrimary.z, 0.34f);
    c[ImGuiCol_HeaderActive]         = ImVec4(t.accentPrimary.x, t.accentPrimary.y, t.accentPrimary.z, 0.45f);
    c[ImGuiCol_Separator]            = t.border;
    c[ImGuiCol_SeparatorHovered]     = t.accentPrimary;
    c[ImGuiCol_SeparatorActive]      = t.accentPrimary;
    c[ImGuiCol_Tab]                  = t.frameBg;
    c[ImGuiCol_TabHovered]           = t.frameHoverBg;
    c[ImGuiCol_TabActive]            = t.accentPrimary;
    c[ImGuiCol_ModalWindowDimBg]     = ImVec4(0.02f, 0.02f, 0.04f, 0.65f);
}

void DrawShowcaseHeroBackground(ImDrawList* dl, const Texture& tex,
                                const ImVec2& min, const ImVec2& max, const ThemeConfig& t) {
    if (!tex.IsValid()) return;
    // Draw artwork vivid and crisp in the workspace!
    DrawCoverImage(dl, tex, min, max, 1.0f);

    const float w = max.x - min.x;
    const float h = max.y - min.y;
    const ImU32 bgOpaque = ToCol32(t.windowBg, 0.90f);
    const ImU32 bgMid    = ToCol32(t.windowBg, 0.36f);
    const ImU32 bgClear  = ToCol32(t.windowBg, 0.0f);

    // Directional left-edge hero mask (keeps right/top-right vivid while keeping text readable!)
    dl->AddRectFilledMultiColor(
        min, ImVec2(min.x + w * 0.56f, max.y),
        bgOpaque, bgClear, bgClear, bgOpaque);

    // Soft bottom vignette into windowBg
    dl->AddRectFilledMultiColor(
        ImVec2(min.x, min.y + h * 0.46f), max,
        bgClear, bgClear, ToCol32(t.windowBg, 0.88f), ToCol32(t.windowBg, 0.88f));

    // Gentle top-edge tint behind hero title
    dl->AddRectFilledMultiColor(
        min, ImVec2(max.x, min.y + 115.0f),
        bgMid, bgClear, bgClear, bgClear);
}

void DrawBackgroundDecor(ImDrawList* dl, const ImVec2& min, const ImVec2& max, const ThemeConfig& t) {
    if (t.isIndustrial) {
        const float step = 38.0f;
        const ImU32 lineCol = ToCol32(t.gridLine, t.isDark ? 0.85f : 0.48f);
        const ImU32 crossCol = ToCol32(t.accentPrimary, 0.18f);
        for (float x = min.x; x < max.x; x += step) {
            dl->AddLine(ImVec2(x, min.y), ImVec2(x, max.y), lineCol, 1.0f);
        }
        for (float y = min.y; y < max.y; y += step) {
            dl->AddLine(ImVec2(min.x, y), ImVec2(max.x, y), lineCol, 1.0f);
        }
        for (float x = min.x + step * 3.0f; x < max.x; x += step * 5.0f) {
            for (float y = min.y + step * 2.0f; y < max.y; y += step * 4.0f) {
                dl->AddLine(ImVec2(x - 4, y), ImVec2(x + 4, y), crossCol, 1.0f);
                dl->AddLine(ImVec2(x, y - 4), ImVec2(x, y + 4), crossCol, 1.0f);
            }
        }
        if (!t.isShowcase) {
            const ImVec2 a(max.x - 240.0f, min.y);
            const ImVec2 b(max.x, min.y);
            const ImVec2 c(max.x, min.y + 170.0f);
            dl->AddTriangleFilled(a, b, c, ToCol32(t.accentPrimary, 0.05f));
            dl->AddLine(a, c, ToCol32(t.accentPrimary, 0.25f), 1.5f);
        }
    } else if (t.isDark && !t.isShowcase) {
        const ImVec2 g1(max.x - 160.0f, min.y + 80.0f);
        dl->AddCircleFilled(g1, 280.0f, ToCol32(t.accentPrimary, 0.05f), 48);
        dl->AddCircleFilled(g1, 170.0f, ToCol32(t.accentSecondary, 0.045f), 40);
    }
}

void DrawRadialGlow(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                    const ImVec4& color, float spread, float rounding, float alphaMult) {
    constexpr int kLayers = 4;
    for (int i = kLayers; i >= 1; --i) {
        const float frac = static_cast<float>(i) / static_cast<float>(kLayers);
        const float pad = spread * frac;
        const float a = (1.0f - frac * 0.72f) * 0.22f * alphaMult;
        dl->AddRectFilled(
            ImVec2(min.x - pad, min.y - pad),
            ImVec2(max.x + pad, max.y + pad),
            ToCol32(color, a),
            rounding + pad * 0.8f);
    }
}

void DrawGradientRect(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                      const ImVec4& colLeft, const ImVec4& colRight, float rounding, float alphaMult) {
    if (max.x <= min.x || max.y <= min.y) return;
    const ImU32 cL = ToCol32(colLeft, alphaMult);
    const ImU32 cR = ToCol32(colRight, alphaMult);
    const int vtxStart = dl->VtxBuffer.Size;
    dl->AddRectFilled(min, max, IM_COL32_WHITE, rounding);
    const int vtxEnd = dl->VtxBuffer.Size;
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(
        dl, vtxStart, vtxEnd, min, ImVec2(max.x, min.y), cL, cR);
}

void DrawShimmerBar(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                    float fraction, const ImVec4& colL, const ImVec4& colR,
                    float rounding, float timeSec, bool shimmer) {
    const float w = max.x - min.x;
    const float h = max.y - min.y;
    const float f = std::clamp(fraction, 0.0f, 1.0f);
    if (f <= 0.002f || w <= 2.0f || h <= 1.0f) return;

    const float r = std::min(rounding, h * 0.5f);
    const float fw = std::max(h, w * f);
    const ImVec2 fMax(min.x + std::min(w, fw), max.y);
    DrawGradientRect(dl, min, fMax, colL, colR, r);

    // Subtle, silky double-gradient gloss highlight (no harsh white block!)
    if (shimmer && fw > 48.0f) {
        const float cycle = std::fmod(timeSec * 0.36f, 1.0f);
        if (cycle < 0.72f) {
            const float t = cycle / 0.72f;
            const float eased = t * t * (3.0f - 2.0f * t);
            const float bandW = std::min(90.0f, fw * 0.42f);
            const float cx = min.x + (fw + bandW) * eased - bandW * 0.5f;
            dl->PushClipRect(min, fMax, true);
            const ImU32 clearW = IM_COL32(255, 255, 255, 0);
            const ImU32 peakW  = IM_COL32(255, 255, 255, 38);
            dl->AddRectFilledMultiColor(ImVec2(cx - bandW * 0.5f, min.y), ImVec2(cx, max.y),
                                        clearW, peakW, peakW, clearW);
            dl->AddRectFilledMultiColor(ImVec2(cx, min.y), ImVec2(cx + bandW * 0.5f, max.y),
                                        peakW, clearW, clearW, peakW);
            dl->PopClipRect();
        }
    }
}

void DrawThemedSurface(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                       CardSurfaceStyle surface, const ThemeConfig& t,
                       bool hovered, bool accentBorder, float rounding) {
    const ImVec4 baseBg = hovered ? t.cardHoverBg : t.cardBg;
    switch (surface) {
        case CardSurfaceStyle::FrostedGlass:
            dl->AddRectFilled(min, max, ToCol32(baseBg, t.isDark ? 0.88f : 0.90f), rounding);
            // Crisp specular top glass highlight
            dl->AddLine(ImVec2(min.x + rounding, min.y + 1.0f), ImVec2(max.x - rounding, min.y + 1.0f),
                        t.isDark ? IM_COL32(255, 255, 255, 42) : IM_COL32(255, 255, 255, 190), 1.0f);
            break;
        case CardSurfaceStyle::WindowsAcrylic:
            if (t.frostedButtons) {
                const ImVec4 frostBase = t.isDark
                    ? ImVec4(0.05f, 0.07f, 0.14f, hovered ? 0.82f : 0.72f)
                    : ImVec4(0.98f, 0.99f, 1.00f, hovered ? 0.92f : 0.82f);
                dl->AddRectFilled(min, max, ToCol32(frostBase), rounding);
                dl->AddRectFilledMultiColor(
                    min, max,
                    t.isDark ? IM_COL32(255, 255, 255, 22) : IM_COL32(255, 255, 255, 110),
                    t.isDark ? IM_COL32(255, 255, 255, 16) : IM_COL32(255, 255, 255, 90),
                    IM_COL32(255, 255, 255, 0),
                    IM_COL32(255, 255, 255, 0));
                dl->AddLine(ImVec2(min.x + rounding, min.y + 1.0f), ImVec2(max.x - rounding, min.y + 1.0f),
                            t.isDark ? IM_COL32(255, 255, 255, 36) : IM_COL32(255, 255, 255, 195), 1.0f);
            } else {
                dl->AddRectFilled(min, max, ToCol32(baseBg, t.isDark ? 0.82f : 0.86f), rounding);
                // Subtle acrylic inner bevel highlight
                dl->AddRect(ImVec2(min.x + 1.0f, min.y + 1.0f), ImVec2(max.x - 1.0f, max.y - 1.0f),
                            t.isDark ? IM_COL32(255, 255, 255, 24) : IM_COL32(255, 255, 255, 160),
                            std::max(0.0f, rounding - 1.0f), ImDrawFlags_None, 1.0f);
            }
            break;
        case CardSurfaceStyle::GhostOutline:
            if (t.frostedButtons) {
                const ImVec4 frostBase = t.isDark
                    ? ImVec4(0.05f, 0.07f, 0.14f, hovered ? 0.82f : 0.72f)
                    : ImVec4(0.98f, 0.99f, 1.00f, hovered ? 0.92f : 0.82f);
                dl->AddRectFilled(min, max, ToCol32(frostBase), rounding);
                if (hovered) {
                    dl->AddRectFilled(min, max, ToCol32(t.accentPrimary, 0.14f), rounding);
                }
                dl->AddLine(ImVec2(min.x + rounding, min.y + 1.0f), ImVec2(max.x - rounding, min.y + 1.0f),
                            t.isDark ? IM_COL32(255, 255, 255, 36) : IM_COL32(255, 255, 255, 195), 1.0f);
            } else {
                dl->AddRectFilled(min, max,
                                  ToCol32(hovered ? t.accentPrimary : baseBg,
                                          hovered ? 0.16f : (t.isDark ? 0.42f : 0.48f)),
                                  rounding);
            }
            break;
        case CardSurfaceStyle::Solid:
        default:
            dl->AddRectFilled(min, max, ToCol32(baseBg), rounding);
            break;
    }

    const ImVec4 bCol = (hovered || accentBorder) ? t.borderAccent : t.border;
    dl->AddRect(min, max, ToCol32(bCol), rounding, ImDrawFlags_None,
                (surface == CardSurfaceStyle::GhostOutline && hovered) ? 1.5f : 1.0f);
}

void DrawCornerBrackets(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                        ImU32 color, float length, float thickness) {
    dl->AddLine(min, ImVec2(min.x + length, min.y), color, thickness);
    dl->AddLine(min, ImVec2(min.x, min.y + length), color, thickness);
    dl->AddLine(ImVec2(max.x, min.y), ImVec2(max.x - length, min.y), color, thickness);
    dl->AddLine(ImVec2(max.x, min.y), ImVec2(max.x, min.y + length), color, thickness);
    dl->AddLine(ImVec2(min.x, max.y), ImVec2(min.x + length, max.y), color, thickness);
    dl->AddLine(ImVec2(min.x, max.y), ImVec2(min.x, max.y - length), color, thickness);
    dl->AddLine(max, ImVec2(max.x - length, max.y), color, thickness);
    dl->AddLine(max, ImVec2(max.x, max.y - length), color, thickness);
}

void DrawRingGauge(ImDrawList* dl, const ImVec2& center, float radius, float thickness,
                   float fraction, const ImVec4& colStart, const ImVec4& colEnd, const ImVec4& bgCol) {
    constexpr float kPi = 3.14159265359f;
    constexpr int kSegments = 64;
    const float f = std::clamp(fraction, 0.0f, 1.0f);

    dl->PathClear();
    dl->PathArcTo(center, radius, -kPi * 0.5f, kPi * 1.5f, kSegments);
    dl->PathStroke(ToCol32(bgCol), ImDrawFlags_None, thickness);
    if (f <= 0.002f) return;

    const int activeSegs = std::max(2, static_cast<int>(kSegments * f));
    const float startAngle = -kPi * 0.5f;
    const float totalAngle = 2.0f * kPi * f;

    for (int i = 0; i < activeSegs; ++i) {
        const float t0 = static_cast<float>(i) / static_cast<float>(activeSegs);
        const float t1 = static_cast<float>(i + 1) / static_cast<float>(activeSegs);
        const float a0 = startAngle + totalAngle * t0;
        const float a1 = startAngle + totalAngle * t1 + 0.02f;
        const ImVec4 c(
            colStart.x + (colEnd.x - colStart.x) * t0,
            colStart.y + (colEnd.y - colStart.y) * t0,
            colStart.z + (colEnd.z - colStart.z) * t0,
            colStart.w + (colEnd.w - colStart.w) * t0);
        dl->PathClear();
        dl->PathLineTo(ImVec2(center.x + std::cos(a0) * radius, center.y + std::sin(a0) * radius));
        dl->PathLineTo(ImVec2(center.x + std::cos(a1) * radius, center.y + std::sin(a1) * radius));
        dl->PathStroke(ToCol32(c), ImDrawFlags_None, thickness);
    }
    const ImVec2 pStart(center.x + std::cos(startAngle) * radius, center.y + std::sin(startAngle) * radius);
    const ImVec2 pEnd(center.x + std::cos(startAngle + totalAngle) * radius, center.y + std::sin(startAngle + totalAngle) * radius);
    dl->AddCircleFilled(pStart, thickness * 0.48f, ToCol32(colStart), 12);
    dl->AddCircleFilled(pEnd, thickness * 0.48f, ToCol32(colEnd), 12);
}

void DrawSegmentedBar(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                      float fraction, const ImVec4& colActive, const ImVec4& colBg, int segments) {
    const int n = std::max(1, segments);
    const float gap = 3.0f;
    const float totalW = max.x - min.x;
    const float segW = (totalW - gap * static_cast<float>(n - 1)) / static_cast<float>(n);
    const float filled = std::clamp(fraction, 0.0f, 1.0f) * static_cast<float>(n);
    for (int i = 0; i < n; ++i) {
        const float x0 = min.x + static_cast<float>(i) * (segW + gap);
        const float x1 = x0 + segW;
        dl->AddRectFilled(ImVec2(x0, min.y), ImVec2(x1, max.y),
                          ToCol32((static_cast<float>(i) + 0.5f <= filled) ? colActive : colBg), 1.5f);
    }
}

void DrawSmoothAreaChart(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                         const std::vector<float>& values,
                         const ImVec4& lineCol, const ImVec4& fillCol, const ImVec4& gridCol,
                         const ImVec2& mousePos, int* outHoveredIdx) {
    if (outHoveredIdx) *outHoveredIdx = -1;
    const float w = max.x - min.x;
    const float h = max.y - min.y;
    if (w < 20.0f || h < 14.0f) return;

    dl->AddLine(ImVec2(min.x, min.y + h * 0.33f), ImVec2(max.x, min.y + h * 0.33f), ToCol32(gridCol, 0.45f), 1.0f);
    dl->AddLine(ImVec2(min.x, min.y + h * 0.66f), ImVec2(max.x, min.y + h * 0.66f), ToCol32(gridCol, 0.45f), 1.0f);
    dl->AddLine(ImVec2(min.x, max.y), ImVec2(max.x, max.y), ToCol32(gridCol, 0.80f), 1.0f);

    if (values.size() < 2) {
        dl->AddLine(ImVec2(min.x, max.y - 2.0f), ImVec2(max.x, max.y - 2.0f), ToCol32(lineCol, 0.45f), 1.8f);
        if (values.size() == 1) {
            const ImVec2 pt(min.x + w * 0.5f, min.y + h * 0.45f);
            dl->AddCircleFilled(pt, 4.0f, ToCol32(lineCol), 12);
            if (outHoveredIdx &&
                mousePos.x >= min.x && mousePos.x <= max.x &&
                mousePos.y >= min.y && mousePos.y <= max.y) {
                *outHoveredIdx = 0;
                dl->AddCircleFilled(pt, 7.5f, ToCol32(lineCol, 0.25f), 16);
            }
        }
        return;
    }

    float maxVal = 1.0f;
    for (float v : values) maxVal = std::max(maxVal, v);

    std::vector<ImVec2> pts;
    pts.reserve(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
        const float tx = static_cast<float>(i) / static_cast<float>(values.size() - 1);
        const float ty = std::clamp(values[i] / maxVal, 0.0f, 1.0f);
        pts.push_back(ImVec2(min.x + tx * w, max.y - ty * (h - 8.0f) - 3.0f));
    }

    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        const ImVec2 a = pts[i];
        const ImVec2 b = pts[i + 1];
        const ImVec2 mid1(a.x + (b.x - a.x) * 0.35f, a.y);
        const ImVec2 mid2(a.x + (b.x - a.x) * 0.65f, b.y);
        constexpr int kSteps = 6;
        for (int s = 0; s < kSteps; ++s) {
            const float t0 = static_cast<float>(s) / kSteps;
            const float t1 = static_cast<float>(s + 1) / kSteps;
            auto bez = [&](float t) {
                const float u = 1.0f - t;
                return ImVec2(
                    u*u*u*a.x + 3*u*u*t*mid1.x + 3*u*t*t*mid2.x + t*t*t*b.x,
                    u*u*u*a.y + 3*u*u*t*mid1.y + 3*u*t*t*mid2.y + t*t*t*b.y);
            };
            const ImVec2 p0 = bez(t0);
            const ImVec2 p1 = bez(t1);
            const ImVec2 quad[4] = {p0, p1, ImVec2(p1.x, max.y), ImVec2(p0.x, max.y)};
            dl->AddConvexPolyFilled(quad, 4, ToCol32(fillCol, 0.24f));
            dl->AddLine(p0, p1, ToCol32(lineCol), 2.0f);
        }
    }

    int hoveredIdx = -1;
    if (mousePos.x >= min.x - 4.0f && mousePos.x <= max.x + 4.0f &&
        mousePos.y >= min.y - 4.0f && mousePos.y <= max.y + 4.0f) {
        float bestDist = 1e9f;
        for (size_t i = 0; i < pts.size(); ++i) {
            const float dx = std::fabs(mousePos.x - pts[i].x);
            if (dx < bestDist) {
                bestDist = dx;
                hoveredIdx = static_cast<int>(i);
            }
        }
    }

    if (hoveredIdx >= 0) {
        const ImVec2 hp = pts[hoveredIdx];
        dl->AddLine(ImVec2(hp.x, min.y), ImVec2(hp.x, max.y), ToCol32(lineCol, 0.45f), 1.0f);
        dl->AddCircleFilled(hp, 7.5f, ToCol32(lineCol, 0.28f), 16);
    }

    for (size_t i = 0; i < pts.size(); ++i) {
        const bool isHov = (static_cast<int>(i) == hoveredIdx);
        dl->AddCircleFilled(pts[i], isHov ? 4.2f : 2.6f, ToCol32(lineCol), 12);
    }

    if (outHoveredIdx) *outHoveredIdx = hoveredIdx;
}

void DrawIconPlay(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float r = s * 0.44f;
    dl->AddTriangleFilled(
        ImVec2(c.x - r * 0.70f, c.y - r),
        ImVec2(c.x - r * 0.70f, c.y + r),
        ImVec2(c.x + r * 0.95f, c.y),
        col);
}

void DrawIconStop(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float h = s * 0.36f;
    dl->AddRectFilled(ImVec2(c.x - h, c.y - h), ImVec2(c.x + h, c.y + h), col, 2.0f);
}

void DrawIconFolder(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float h = s * 0.42f;
    const ImVec2 poly[6] = {
        ImVec2(c.x - h, c.y - h * 0.75f),
        ImVec2(c.x - h * 0.15f, c.y - h * 0.75f),
        ImVec2(c.x + h * 0.05f, c.y - h * 0.40f),
        ImVec2(c.x + h, c.y - h * 0.40f),
        ImVec2(c.x + h, c.y + h * 0.75f),
        ImVec2(c.x - h, c.y + h * 0.75f)
    };
    dl->AddPolyline(poly, 6, col, ImDrawFlags_Closed, 1.5f);
}

void DrawIconFile(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float w = s * 0.34f;
    const float h = s * 0.44f;
    const ImVec2 poly[5] = {
        ImVec2(c.x - w, c.y - h), ImVec2(c.x + w * 0.35f, c.y - h),
        ImVec2(c.x + w, c.y - h * 0.35f), ImVec2(c.x + w, c.y + h), ImVec2(c.x - w, c.y + h)
    };
    dl->AddPolyline(poly, 5, col, ImDrawFlags_Closed, 1.5f);
    dl->AddLine(ImVec2(c.x - w * 0.50f, c.y - h * 0.10f), ImVec2(c.x + w * 0.50f, c.y - h * 0.10f), col, 1.3f);
    dl->AddLine(ImVec2(c.x - w * 0.50f, c.y + h * 0.30f), ImVec2(c.x + w * 0.50f, c.y + h * 0.30f), col, 1.3f);
    dl->AddLine(ImVec2(c.x - w * 0.50f, c.y + h * 0.65f), ImVec2(c.x + w * 0.15f, c.y + h * 0.65f), col, 1.3f);
}

void DrawIconCrash(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float r = s * 0.45f;
    dl->AddTriangle(ImVec2(c.x, c.y - r * 0.90f), ImVec2(c.x - r, c.y + r * 0.85f),
                    ImVec2(c.x + r, c.y + r * 0.85f), col, 1.6f);
    dl->AddLine(ImVec2(c.x, c.y - r * 0.25f), ImVec2(c.x, c.y + r * 0.25f), col, 1.6f);
    dl->AddCircleFilled(ImVec2(c.x, c.y + r * 0.55f), 1.2f, col, 8);
}

void DrawIconSettings(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float rOuter = s * 0.42f;
    const float rBase = s * 0.30f;
    const float rHole = s * 0.13f;
    constexpr int kTeeth = 8;
    constexpr float kTwoPi = 6.2831853f;
    ImVec2 pts[kTeeth * 2];
    for (int i = 0; i < kTeeth; ++i) {
        const float a0 = kTwoPi * (static_cast<float>(i) / kTeeth);
        const float a1 = a0 + (kTwoPi / kTeeth) * 0.42f;
        pts[i * 2] = ImVec2(c.x + std::cos(a0) * rOuter, c.y + std::sin(a0) * rOuter);
        pts[i * 2 + 1] = ImVec2(c.x + std::cos(a1) * rBase, c.y + std::sin(a1) * rBase);
    }
    dl->AddPolyline(pts, kTeeth * 2, col, ImDrawFlags_Closed, 1.45f);
    dl->AddCircle(c, rHole, col, 16, 1.45f);
}

void DrawIconGlobe(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float r = s * 0.42f;
    dl->AddCircle(c, r, col, 20, 1.45f);
    dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), col, 1.2f);
    dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r), col, 1.1f);
    dl->AddEllipse(c, ImVec2(r * 0.48f, r), col, 0.0f, 18, 1.2f);
}

void DrawIconCube(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float r = s * 0.44f;
    const ImVec2 top(c.x, c.y - r);
    const ImVec2 rt(c.x + r * 0.87f, c.y - r * 0.48f);
    const ImVec2 rb(c.x + r * 0.87f, c.y + r * 0.48f);
    const ImVec2 bot(c.x, c.y + r);
    const ImVec2 lb(c.x - r * 0.87f, c.y + r * 0.48f);
    const ImVec2 lt(c.x - r * 0.87f, c.y - r * 0.48f);
    const ImVec2 hex[6] = {top, rt, rb, bot, lb, lt};
    dl->AddPolyline(hex, 6, col, ImDrawFlags_Closed, 1.65f);
    dl->AddLine(c, top, col, 1.45f);
    dl->AddLine(c, rb, col, 1.45f);
    dl->AddLine(c, lb, col, 1.45f);
}

void DrawIconPlus(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float h = s * 0.38f;
    dl->AddLine(ImVec2(c.x - h, c.y), ImVec2(c.x + h, c.y), col, 1.9f);
    dl->AddLine(ImVec2(c.x, c.y - h), ImVec2(c.x, c.y + h), col, 1.9f);
}

void DrawIconImport(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float r = s * 0.42f;
    dl->AddLine(ImVec2(c.x, c.y - r * 0.85f), ImVec2(c.x, c.y + r * 0.35f), col, 1.6f);
    dl->AddLine(ImVec2(c.x - r * 0.42f, c.y - r * 0.05f), ImVec2(c.x, c.y + r * 0.38f), col, 1.6f);
    dl->AddLine(ImVec2(c.x + r * 0.42f, c.y - r * 0.05f), ImVec2(c.x, c.y + r * 0.38f), col, 1.6f);
    const ImVec2 tray[4] = {
        ImVec2(c.x - r * 0.80f, c.y + r * 0.25f),
        ImVec2(c.x - r * 0.80f, c.y + r * 0.80f),
        ImVec2(c.x + r * 0.80f, c.y + r * 0.80f),
        ImVec2(c.x + r * 0.80f, c.y + r * 0.25f)
    };
    dl->AddPolyline(tray, 4, col, ImDrawFlags_None, 1.5f);
}

void DrawIconEdit(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float r = s * 0.42f;
    dl->AddLine(ImVec2(c.x - r * 0.65f, c.y + r * 0.65f), ImVec2(c.x + r * 0.55f, c.y - r * 0.55f), col, 2.2f);
    dl->AddTriangleFilled(
        ImVec2(c.x - r * 0.85f, c.y + r * 0.85f),
        ImVec2(c.x - r * 0.72f, c.y + r * 0.35f),
        ImVec2(c.x - r * 0.35f, c.y + r * 0.72f),
        col);
    dl->AddLine(ImVec2(c.x + r * 0.40f, c.y - r * 0.70f), ImVec2(c.x + r * 0.72f, c.y - r * 0.38f), col, 1.8f);
}

void DrawIconTrash(ImDrawList* dl, const ImVec2& center, float s, ImU32 col) {
    const ImVec2 c = Snap(center);
    const float w = s * 0.32f;
    const float h = s * 0.42f;
    dl->AddLine(ImVec2(c.x - w * 1.25f, c.y - h * 0.55f), ImVec2(c.x + w * 1.25f, c.y - h * 0.55f), col, 1.6f);
    dl->AddLine(ImVec2(c.x - w * 0.45f, c.y - h * 0.88f), ImVec2(c.x + w * 0.45f, c.y - h * 0.88f), col, 1.5f);
    dl->AddLine(ImVec2(c.x - w * 0.45f, c.y - h * 0.88f), ImVec2(c.x - w * 0.55f, c.y - h * 0.55f), col, 1.3f);
    dl->AddLine(ImVec2(c.x + w * 0.45f, c.y - h * 0.88f), ImVec2(c.x + w * 0.55f, c.y - h * 0.55f), col, 1.3f);
    const ImVec2 body[4] = {
        ImVec2(c.x - w * 0.92f, c.y - h * 0.55f),
        ImVec2(c.x + w * 0.92f, c.y - h * 0.55f),
        ImVec2(c.x + w * 0.72f, c.y + h * 0.88f),
        ImVec2(c.x - w * 0.72f, c.y + h * 0.88f)
    };
    dl->AddPolyline(body, 4, col, ImDrawFlags_Closed, 1.5f);
    dl->AddLine(ImVec2(c.x - w * 0.28f, c.y - h * 0.15f), ImVec2(c.x - w * 0.22f, c.y + h * 0.55f), col, 1.2f);
    dl->AddLine(ImVec2(c.x + w * 0.28f, c.y - h * 0.15f), ImVec2(c.x + w * 0.22f, c.y + h * 0.55f), col, 1.2f);
}

} // namespace mcl::ui
