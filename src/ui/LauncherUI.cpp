#include "ui/LauncherUI.h"
#include "AppVersion.h"
#include "core/Crypto.h"
#include "core/Encoding.h"
#include "core/Logger.h"
#include "core/WinHandles.h"
#include "i18n/I18n.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace mcl::ui {

namespace fs = std::filesystem;

namespace {

constexpr float kFactRotateSeconds = 8.5f;

void CopyToBuf(char* dst, size_t dstSize, const std::string& src) {
    if (dstSize == 0) return;
    std::snprintf(dst, dstSize, "%s", src.c_str());
}

std::string FitTextWithEllipsis(ImFont* font, const std::string& text, float maxWidth) {
    if (!font || maxWidth <= 4.0f || text.empty()) return text;
    if (font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, text.c_str()).x <= maxWidth) {
        return text;
    }
    // Trim by UTF-8 code points until "prefix..." fits within maxWidth
    std::vector<size_t> boundaries;
    for (size_t i = 0; i < text.size();) {
        boundaries.push_back(i);
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if ((c & 0x80) == 0) i += 1;
        else if ((c & 0xE0) == 0xC0) i += 2;
        else if ((c & 0xF0) == 0xE0) i += 3;
        else i += 4;
    }
    while (!boundaries.empty()) {
        const size_t cut = boundaries.back();
        boundaries.pop_back();
        const std::string candidate = text.substr(0, cut) + "…";
        if (font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, candidate.c_str()).x <= maxWidth) {
            return candidate;
        }
    }
    return "…";
}

size_t CountInstalledMods(const fs::path& instDir) {
    std::error_code ec;
    const fs::path modsDir = instDir / "mods";
    if (!fs::is_directory(modsDir, ec)) return 0;
    size_t count = 0;
    for (const auto& entry : fs::directory_iterator(modsDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = core::ToLowerAscii(core::PathToUtf8(entry.path().extension()));
        if (ext == ".jar") ++count;
    }
    return count;
}

bool UrlHostLooksPrivateWithoutPort(const std::string& rawUrl) {
    std::string s = core::Trim(rawUrl);
    if (s.empty()) return false;
    const auto schemePos = s.find("://");
    if (schemePos != std::string::npos) {
        s = s.substr(schemePos + 3);
    }
    const auto slashPos = s.find('/');
    const std::string authority = (slashPos == std::string::npos) ? s : s.substr(0, slashPos);
    if (authority.empty() || authority.find(':') != std::string::npos) return false;
    auto startsWith = [&](const char* prefix) {
        return authority.rfind(prefix, 0) == 0;
    };
    if (startsWith("100.") || startsWith("192.168.") || startsWith("10.") || startsWith("26.")) {
        return true;
    }
    if (startsWith("172.")) {
        const size_t dot2 = authority.find('.', 4);
        if (dot2 != std::string::npos) {
            const int second = std::atoi(authority.substr(4, dot2 - 4).c_str());
            if (second >= 16 && second <= 31) return true;
        }
    }
    return false;
}

void CopyTextToClipboard(const std::string& text) {
    ImGui::SetClipboardText(text.c_str());
}

bool DrawSegmentedTab(ImDrawList* dl, ImFont* font, const char* id, const char* label,
                      const ImVec2& min, const ImVec2& max, bool active, const ThemeConfig& t) {
    ImGui::SetCursorScreenPos(min);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(max.x - min.x, max.y - min.y));
    const bool hovered = ImGui::IsItemHovered();
    const float r = std::min(8.0f, t.frameRounding);
    if (active) {
        dl->AddRectFilled(min, max, ToCol32(t.accentPrimary, t.isDark ? 0.28f : 0.16f), r);
        dl->AddRect(min, max, ToCol32(t.accentPrimary, 0.85f), r, ImDrawFlags_None, 1.2f);
    } else if (hovered) {
        dl->AddRectFilled(min, max, ToCol32(t.accentPrimary, 0.08f), r);
    }
    const ImVec2 ts = font->CalcTextSizeA(font->FontSize, max.x - min.x - 10.0f, 0.0f, label);
    dl->AddText(font, font->FontSize,
                ImVec2(std::round(min.x + (max.x - min.x - ts.x) * 0.5f),
                       std::round(min.y + (max.y - min.y - ts.y) * 0.5f - 0.5f)),
                ToCol32(active ? t.textAccent : t.textSecondary), label);
    return pressed;
}

std::string StatusLabel(config::SyncStatus st, bool isRunning, bool isLocal) {
    if (isRunning) return i18n::Tr("Запущена", "Running");
    if (isLocal) return i18n::Tr("Готова к запуску", "Ready to play");
    switch (st) {
        case config::SyncStatus::Ready:    return i18n::Tr("Актуальна", "Up to date");
        case config::SyncStatus::Syncing:  return i18n::Tr("Обновляется", "Syncing");
        case config::SyncStatus::Outdated: return i18n::Tr("Есть обновление", "Update available");
        case config::SyncStatus::Error:    return i18n::Tr("Ошибка связи", "Connection error");
        default:                           return i18n::Tr("Готова к проверке", "Ready to check");
    }
}

ImVec4 StatusColor(config::SyncStatus st, bool isRunning, bool isLocal, const ThemeConfig& t) {
    if (isRunning) return t.accentPrimary;
    if (isLocal) return t.statusReady;
    switch (st) {
        case config::SyncStatus::Ready:    return t.statusReady;
        case config::SyncStatus::Syncing:  return t.statusSyncing;
        case config::SyncStatus::Outdated: return t.statusWarning;
        case config::SyncStatus::Error:    return t.statusError;
        default:                           return t.textSecondary;
    }
}

std::string FormatKmShort(uint64_t distanceCm) {
    const double km = static_cast<double>(distanceCm) / 100000.0;
    char buf[32];
    if (km < 0.1 && distanceCm > 0) {
        std::snprintf(buf, sizeof(buf), i18n::IsEn() ? "%.0f m" : "%.0f м", static_cast<double>(distanceCm) / 100.0);
        return buf;
    }
    std::snprintf(buf, sizeof(buf), i18n::IsEn() ? "%.1f km" : "%.1f км", km);
    return buf;
}

void DrawButtonIconText(ImDrawList* dl, ImFont* font,
                        const ImVec2& min, const ImVec2& max,
                        const char* label, const ImVec4& textCol,
                        const std::function<void(ImDrawList*, const ImVec2&, float, ImU32)>& drawIcon,
                        ImU32 iconCol) {
    const float h = max.y - min.y;
    const ImVec2 iconCenter(std::round(min.x + 19.0f), std::round(min.y + h * 0.5f));
    if (drawIcon) drawIcon(dl, iconCenter, 14.5f, iconCol);
    const ImVec2 ts = font->CalcTextSizeA(font->FontSize, max.x - min.x - 40.0f, 0.0f, label);
    dl->AddText(font, font->FontSize,
                ImVec2(std::round(min.x + 34.0f), std::round(min.y + (h - ts.y) * 0.5f - 0.5f)),
                ToCol32(textCol), label);
}

bool ThemedActionButton(ImDrawList* dl, ImFont* font, const char* id, const char* label,
                        const ImVec2& size, const ThemeConfig& t,
                        const std::function<void(ImDrawList*, const ImVec2&, float, ImU32)>& iconFn,
                        bool accentIcon = true) {
    const ImVec2 bMin = ImGui::GetCursorScreenPos();
    const ImVec2 bMax(bMin.x + size.x, bMin.y + size.y);
    const bool pressed = ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();

    if (t.enableGlow && hovered) {
        DrawRadialGlow(dl, bMin, bMax, t.accentPrimary, 6.0f, t.frameRounding, 0.7f);
    }
    DrawThemedSurface(dl, bMin, bMax, t.buttonSurface, t, hovered, hovered && accentIcon, t.frameRounding);
    if (active) {
        dl->AddRectFilled(bMin, bMax, ToCol32(t.accentPrimary, 0.18f), t.frameRounding);
    }
    const ImU32 icCol = ToCol32(accentIcon ? t.accentPrimary : t.textSecondary);
    DrawButtonIconText(dl, font, bMin, bMax, label, t.textPrimary, iconFn, icCol);
    return pressed;
}

void DrawPillBar(ImDrawList* dl, const ImVec2& min, const ImVec2& max,
                 float fraction, const ImVec4& colL, const ImVec4& colR, const ImVec4& trackCol) {
    const float h = max.y - min.y;
    const float r = h * 0.5f;
    dl->AddRectFilled(min, max, ToCol32(trackCol, 0.75f), r);
    const float f = std::clamp(fraction, 0.0f, 1.0f);
    if (f > 0.005f) {
        const float fw = std::max(h, (max.x - min.x) * f);
        DrawGradientRect(dl, min, ImVec2(min.x + std::min(max.x - min.x, fw), max.y), colL, colR, r);
    }
}

void ShowStyledTooltip(const ThemeConfig& t, ImFont* font, const std::string& text) {
    if (text.empty()) return;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, std::max(8.0f, t.frameRounding));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 0.97f));
    ImGui::PushStyleColor(ImGuiCol_Border, t.borderAccent);
    ImGui::BeginTooltip();
    if (font) ImGui::PushFont(font);
    ImGui::TextColored(t.textPrimary, "%s", text.c_str());
    if (font) ImGui::PopFont();
    ImGui::EndTooltip();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}

} // namespace

LauncherUI::LauncherUI(WindowCallbacks callbacks)
    : callbacks_(std::move(callbacks)),
      appDir_(config::GetAppDir()),
      rootDir_(config::GetDefaultRootDir()) {}

LauncherUI::~LauncherUI() {
    Shutdown();
}

void LauncherUI::Initialize() {
    const fs::path cfgPath = config::GetConfigPath(rootDir_);
    std::error_code ec;
    showOnboarding_ = !fs::is_regular_file(cfgPath, ec);
    mainEnterT_ = showOnboarding_ ? 0.0f : 0.0f;

    config_ = config::LoadConfig(cfgPath);
    i18n::SetLangCode(config_.language);
    systemRamMb_ = config::GetTotalSystemRamMb();
    detectedJavas_ = config::DetectJavaInstallations();
    externalNicknames_ = importer::DetectExternalNicknames();
    externalJvmPresets_ = importer::DetectExternalJvmPresets();
    suggestedNickIdx_ = 0;
    nickBannerDismissed_ = false;

    CopyToBuf(bottomNickBuf_, sizeof(bottomNickBuf_), config_.playerName);
    CopyToBuf(playerNameBuf_, sizeof(playerNameBuf_), config_.playerName);
    CopyToBuf(customUuidBuf_, sizeof(customUuidBuf_), config_.customUuid);
    CopyToBuf(javaPathBuf_, sizeof(javaPathBuf_), config_.javaPath);
    CopyToBuf(jvmArgsBuf_, sizeof(jvmArgsBuf_), config_.defaultJvmArgs);
    CopyToBuf(updateUrlBuf_, sizeof(updateUrlBuf_),
              config_.updateManifestUrl.empty() ? app::kDefaultUpdateManifestUrl : config_.updateManifestUrl);

    LoadFonts();
    LoadThumbnails();
    ApplyCurrentTheme();
    EnsureActiveTexturesLoaded(CurrentTheme());

    discord_.Start();
    discord_.Configure(config_.discordRpcEnabled);

    if (!config_.selectedInstanceId.empty()) {
        RefreshSelectedInstanceData();
    } else if (!config_.instances.empty()) {
        SelectInstance(config_.instances.front().id);
    } else {
        UpdateDiscordIdlePresence();
    }

    if (!showOnboarding_) {
        CheckForUpdatesAsync(false);
    }
}

void LauncherUI::Shutdown() {
    for (auto& task : bgThreads_) {
        if (task.thread.joinable()) task.thread.request_stop();
    }
    for (auto& task : bgThreads_) {
        if (task.thread.joinable()) task.thread.join();
    }
    bgThreads_.clear();

    discord_.Shutdown();
    shareServer_.Stop();
    metaTasks_.WaitAndShutdown();
    tasks_.WaitAndShutdown();
    gameLauncher_.WaitAndShutdown();
    themeThumbs_.clear();
    activeBgTex_.Release();
    activeSettingsBgTex_.Release();
    if (!showOnboarding_ || onboardingExiting_) {
        SaveConfig();
    }
}

void LauncherUI::PruneFinishedBgThreads() {
    std::erase_if(bgThreads_, [](BgTask& task) {
        if (task.finished && task.finished->load(std::memory_order_acquire)) {
            if (task.thread.joinable()) task.thread.join();
            return true;
        }
        return false;
    });
}

void LauncherUI::RunBgThread(std::function<void(std::stop_token)> fn) {
    PruneFinishedBgThreads();
    auto done = std::make_shared<std::atomic<bool>>(false);
    BgTask task;
    task.finished = done;
    task.thread = std::jthread([done, fn = std::move(fn)](std::stop_token st) {
        try { fn(st); } catch (...) {}
        done->store(true, std::memory_order_release);
    });
    bgThreads_.push_back(std::move(task));
}

void LauncherUI::LoadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();

    // Build comprehensive Cyrillic + Unicode punctuation range (eliminates ALL '?' glyphs!)
    ImFontGlyphRangesBuilder builder;
    builder.AddRanges(io.Fonts->GetGlyphRangesCyrillic());
    static const ImWchar kExtraRanges[] = {
        0x2010, 0x2027, // hyphens, en/em-dash, quotes, bullet •, ellipsis …
        0x2190, 0x2195, // arrows
        0x2713, 0x2718, // checkmarks
        0x00D7, 0x00D7, // multiplication / close ×
        0
    };
    builder.AddRanges(kExtraRanges);
    glyphRanges_.clear();
    builder.BuildRanges(&glyphRanges_);

    fs::path fontsDir(L"C:\\Windows\\Fonts");
    {
        wchar_t winDir[MAX_PATH]{};
        const UINT len = GetWindowsDirectoryW(winDir, MAX_PATH);
        if (len > 0 && len < MAX_PATH) {
            fontsDir = fs::path(winDir) / L"Fonts";
        }
    }

    auto tryLoad = [&](const wchar_t* filename, float size) -> ImFont* {
        const fs::path full = fontsDir / filename;
        std::error_code ec;
        if (!fs::is_regular_file(full, ec)) return nullptr;
        const std::string utf8 = core::PathToUtf8(full);
        ImFontConfig cfg;
        cfg.OversampleH = 3;
        cfg.OversampleV = 2;
        cfg.PixelSnapH = true;
        return io.Fonts->AddFontFromFileTTF(utf8.c_str(), size, &cfg, glyphRanges_.Data);
    };

    fontSmall_   = tryLoad(L"segoeui.ttf", 13.0f);
    if (!fontSmall_) fontSmall_ = tryLoad(L"arial.ttf", 13.0f);
    if (!fontSmall_) fontSmall_ = tryLoad(L"tahoma.ttf", 13.0f);
    fontRegular_ = tryLoad(L"segoeui.ttf", 15.5f);
    if (!fontRegular_) fontRegular_ = tryLoad(L"arial.ttf", 15.5f);
    if (!fontRegular_) fontRegular_ = tryLoad(L"tahoma.ttf", 15.5f);
    fontBold_    = tryLoad(L"segoeuib.ttf", 16.5f);
    if (!fontBold_) fontBold_ = tryLoad(L"arialbd.ttf", 16.5f);
    fontMetric_  = tryLoad(L"segoeuib.ttf", 22.0f);
    if (!fontMetric_) fontMetric_ = tryLoad(L"arialbd.ttf", 22.0f);
    fontTitle_   = tryLoad(L"segoeuib.ttf", 27.0f);
    if (!fontTitle_) fontTitle_ = tryLoad(L"arialbd.ttf", 27.0f);
    fontMono_    = tryLoad(L"CascadiaMono.ttf", 13.0f);
    if (!fontMono_) fontMono_ = tryLoad(L"consola.ttf", 13.0f);

    if (!fontRegular_) fontRegular_ = io.Fonts->AddFontDefault();
    if (!fontSmall_)   fontSmall_ = fontRegular_;
    if (!fontBold_)    fontBold_ = fontRegular_;
    if (!fontMetric_)  fontMetric_ = fontBold_;
    if (!fontTitle_)   fontTitle_ = fontMetric_;
    if (!fontMono_)    fontMono_ = fontSmall_;
    io.FontDefault = fontRegular_;
}

void LauncherUI::LoadThumbnails() {
    if (!callbacks_.d3dDevice) return;
    const fs::path thumbsDir = appDir_ / "assets" / "themes" / "thumbs";
    for (const auto& t : GetAllThemes()) {
        if (!t.backgroundAsset.empty() && !themeThumbs_.contains(t.backgroundAsset)) {
            Texture tex = LoadTextureFromFile(callbacks_.d3dDevice, thumbsDir / core::Utf8ToPath(t.backgroundAsset));
            if (tex.IsValid()) {
                themeThumbs_.emplace(t.backgroundAsset, std::move(tex));
            }
        }
    }
}

void LauncherUI::EnsureActiveTexturesLoaded(const ThemeConfig& t) {
    if (!callbacks_.d3dDevice) return;

    if (t.backgroundAsset != loadedBgAsset_) {
        activeBgTex_.Release();
        loadedBgAsset_ = t.backgroundAsset;
        if (!t.backgroundAsset.empty()) {
            const fs::path p = appDir_ / "assets" / "themes" / core::Utf8ToPath(t.backgroundAsset);
            activeBgTex_ = LoadTextureFromFile(callbacks_.d3dDevice, p);
        }
    }

    if (t.settingsBgAsset != loadedSettingsBgAsset_) {
        activeSettingsBgTex_.Release();
        loadedSettingsBgAsset_ = t.settingsBgAsset;
        if (!t.settingsBgAsset.empty()) {
            const fs::path p = appDir_ / "assets" / "backgrounds" / core::Utf8ToPath(t.settingsBgAsset);
            activeSettingsBgTex_ = LoadTextureFromFile(callbacks_.d3dDevice, p);
        }
    }
}

const ThemeConfig& LauncherUI::CurrentTheme() const {
    return FindThemeById(config_.themeId);
}

const Texture* LauncherUI::GetThemeThumb(const ThemeConfig& t) const {
    if (t.backgroundAsset.empty()) return nullptr;
    if (auto it = themeThumbs_.find(t.backgroundAsset); it != themeThumbs_.end()) {
        return &it->second;
    }
    return nullptr;
}

void LauncherUI::ApplyCurrentTheme() {
    const ThemeConfig& t = CurrentTheme();
    ApplyTheme(t);
    if (callbacks_.setDarkTitleBar) {
        callbacks_.setDarkTitleBar(t.isDark);
    }
}

void LauncherUI::SetLanguageAndRefresh(const std::string& langCode, bool saveNow) {
    const std::string norm = (langCode == "en" || langCode == "EN") ? "en" : "ru";
    if (config_.language == norm && std::string(i18n::GetLangCode()) == norm) return;
    config_.language = norm;
    i18n::SetLangCode(norm);
    config::WritePreferredLanguage(norm);
    funFacts_ = stats::GenerateFunFacts(currentStats_, currentTelemetry_, currentExtras_.modCount, currentDiskSizeBytes_, false);
    currentFactIdx_ = 0;
    UpdateDiscordIdlePresence();
    if (saveNow) SaveConfig();
}

void LauncherUI::RenderLanguageSwitchPills(const ThemeConfig& t, const char* idPrefix) {
    const bool isEn = i18n::IsEn();
    auto pill = [&](const char* label, const char* code, bool active) {
        ImGui::PushID(idPrefix);
        ImGui::PushID(code);
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, t.accentPrimary);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, t.accentPrimary);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
        }
        if (ImGui::Button(label, ImVec2(48, 28))) {
            SetLanguageAndRefresh(code, !showOnboarding_);
        }
        if (active) ImGui::PopStyleColor(3);
        ImGui::PopID();
        ImGui::PopID();
    };
    pill("RU", "ru", !isEn);
    ImGui::SameLine(0, 6);
    pill("EN", "en", isEn);
}

void LauncherUI::ExecutePortableSelfUninstall() {
    // Remove Desktop & Start Menu shortcuts + Uninstall registry key
    std::error_code ec;
    PWSTR raw = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &raw)) && raw) {
        fs::remove(fs::path(raw) / L"Apex Native MC.lnk", ec);
        CoTaskMemFree(raw);
    }
    raw = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &raw)) && raw) {
        fs::remove(fs::path(raw) / L"Apex Native MC.lnk", ec);
        fs::remove_all(fs::path(raw) / L"Apex Native MC", ec);
        CoTaskMemFree(raw);
    }
    RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\ApexNativeMC");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);

    const bool wipeData = uninstallDeleteUserData_;
    const fs::path exePath = appDir_ / L"ApexNativeMC.exe";
    fs::remove_all(appDir_ / L"assets", ec);
    if (wipeData) {
        fs::remove_all(rootDir_ / L"instances", ec);
        fs::remove_all(rootDir_ / L"shared", ec);
        fs::remove(rootDir_ / L"launcher_config.json", ec);
        if (rootDir_ != appDir_) {
            fs::remove_all(rootDir_, ec);
        }
    }

    const std::wstring cmd = L"/c ping 127.0.0.1 -n 2 >nul & del /f /q \"" + exePath.wstring() +
                             L"\" & rmdir \"" + appDir_.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"cmd.exe", cmd.c_str(), nullptr, SW_HIDE);
    if (callbacks_.requestExit) callbacks_.requestExit();
}

void LauncherUI::SaveConfig() {
    config::SaveConfig(config::GetConfigPath(rootDir_), config_);
}

void LauncherUI::ShowToast(const std::string& title, const std::string& body, bool isError, bool clickableCrash) {
    toastTitle_ = title;
    toastBody_ = body;
    toastIsError_ = isError;
    toastClickableCrash_ = clickableCrash;
    toastDuration_ = clickableCrash ? 14.0f : 4.5f;
    toastTimer_ = toastDuration_;
}

config::InstanceConfig* LauncherUI::GetSelectedInstance() {
    return config_.FindInstance(config_.selectedInstanceId);
}

void LauncherUI::SelectInstance(const std::string& id) {
    if (config_.selectedInstanceId == id && prevSelectedId_ == id) return;
    config_.selectedInstanceId = id;
    prevSelectedId_ = id;
    workspaceFadeTimer_ = 0.0f;
    SaveConfig();
    RefreshSelectedInstanceData();
}

void LauncherUI::RefreshSelectedInstanceData() {
    auto* inst = GetSelectedInstance();
    if (!inst) {
        currentStats_ = {};
        currentTelemetry_ = {};
        currentExtras_ = {};
        currentDiskSizeBytes_ = 0;
        funFacts_.clear();
        latestLogPath_.reset();
        latestCrashPath_.reset();
        UpdateDiscordIdlePresence();
        return;
    }

    const fs::path instDir = config::GetInstanceDir(rootDir_, *inst);
    currentStats_ = stats::LoadInstanceStats(instDir);
    currentExtras_ = config::CountInstanceExtras(instDir);
    latestLogPath_ = stats::FindLatestLog(instDir);
    latestCrashPath_ = stats::FindLatestCrashReport(instDir);
    funFacts_ = stats::GenerateFunFacts(currentStats_, {}, currentExtras_.modCount, currentDiskSizeBytes_, true);
    currentFactIdx_ = 0;
    factTimer_ = 0.0f;

    if (!gameLauncher_.IsGameRunning()) UpdateDiscordIdlePresence();

    const std::string targetId = inst->id;
    metaTasks_.Cancel();
    metaTasks_.StartTask(i18n::Tr("Анализ сборки", "Analyzing instance"), [this, instDir, targetId](core::TaskManager& tm, std::stop_token st) {
        auto tel = stats::ParseLatestWorldTelemetry(instDir, st);
        if (st.stop_requested()) return;
        const auto freshStats = stats::LoadInstanceStats(instDir);
        const auto extras = config::CountInstanceExtras(instDir);
        const auto diskSize = config::CalculateDirectorySizeBytes(instDir, st);
        const auto logP = stats::FindLatestLog(instDir);
        const auto crashP = stats::FindLatestCrashReport(instDir);
        if (st.stop_requested()) return;

        auto facts = stats::GenerateFunFacts(freshStats, tel, extras.modCount, diskSize, true);
        tm.PostUiEvent([this, targetId, tel = std::move(tel), freshStats, extras, diskSize, logP, crashP, facts = std::move(facts)]() {
            if (config_.selectedInstanceId == targetId) {
                currentStats_ = freshStats;
                currentTelemetry_ = tel;
                currentExtras_ = extras;
                currentDiskSizeBytes_ = diskSize;
                latestLogPath_ = logP;
                latestCrashPath_ = crashP;
                funFacts_ = facts;
                currentFactIdx_ = 0;
                factTimer_ = 0.0f;
            }
        });
    });
}

void LauncherUI::OpenEditInstanceModal(const config::InstanceConfig& inst) {
    editingInstanceId_ = inst.id;
    CopyToBuf(editNameBuf_, sizeof(editNameBuf_), inst.name);
    CopyToBuf(editMcVerBuf_, sizeof(editMcVerBuf_), inst.mcVersion);
    if (inst.loader == config::LoaderType::NeoForge) editLoaderIdx_ = 1;
    else if (inst.loader == config::LoaderType::Forge) editLoaderIdx_ = 2;
    else editLoaderIdx_ = 0;
    CopyToBuf(editLoaderVerBuf_, sizeof(editLoaderVerBuf_), inst.loaderVersion);
    CopyToBuf(editRamBuf_, sizeof(editRamBuf_), inst.ramMb > 0 ? std::to_string(inst.ramMb) : "");
    CopyToBuf(editJavaBuf_, sizeof(editJavaBuf_), inst.customJavaPath);
    CopyToBuf(editJvmBuf_, sizeof(editJvmBuf_), inst.customJvmArgs);
    CopyToBuf(editUrlBuf_, sizeof(editUrlBuf_), inst.manifestUrl);
    CopyToBuf(editTokenBuf_, sizeof(editTokenBuf_), inst.authToken);
    activeModal_ = ActiveModal::EditInstance;
}

void LauncherUI::TriggerNetworkStatusCheck(const config::InstanceConfig& inst) {
    if (inst.kind != config::InstanceKind::Network || inst.manifestUrl.empty()) return;
    syncStatuses_[inst.id] = config::SyncStatus::Syncing;
    const fs::path instDir = config::GetInstanceDir(rootDir_, inst);
    const std::string id = inst.id;
    const std::string url = inst.manifestUrl;
    const std::string token = inst.authToken;

    tasks_.StartTask(std::string(i18n::Tr("Проверка ", "Checking ")) + inst.name, [this, id, instDir, url, token](core::TaskManager& tm, std::stop_token st) {
        tm.SetIndeterminate(true, i18n::Tr("Проверка обновлений...", "Checking for updates..."));
        const auto stResult = sync::QuickCheckStatus(instDir, url, token, st);
        tm.PostUiEvent([this, id, stResult]() {
            syncStatuses_[id] = stResult;
            if (stResult == config::SyncStatus::Ready) ShowToast(i18n::Tr("Сборка актуальна", "Up to date"), i18n::Tr("Все файлы на месте и совпадают.", "All files are present and verified."));
            else if (stResult == config::SyncStatus::Outdated) ShowToast(i18n::Tr("Есть обновление", "Update available"), i18n::Tr("Нажмите «Играть», чтобы докачать новые файлы.", "Click Play to download the latest files."));
            else if (stResult == config::SyncStatus::Error) ShowToast(i18n::Tr("Нет связи с сервером", "Connection failed"), i18n::Tr("Не удалось прочитать manifest.json.", "Failed to read manifest.json."), true);
        });
    });
}

void LauncherUI::UpdateDiscordIdlePresence() {
    auto* inst = GetSelectedInstance();
    if (inst) discord_.SetLauncherActivity(inst->name, inst->LoaderBadge());
    else discord_.SetLauncherActivity("", "");
}

void LauncherUI::FetchVersionsAsync() {
    if (loadingVersions_) return;
    loadingVersions_ = true;
    RunBgThread([this](std::stop_token st) {
        auto list = installer::FetchVanillaVersions(false, st);
        if (st.stop_requested()) return;
        tasks_.PostUiEvent([this, list = std::move(list)]() {
            loadingVersions_ = false;
            if (!list.empty()) {
                vanillaVersions_.clear();
                for (const auto& v : list) vanillaVersions_.push_back(v.id);
                selectedVanillaIdx_ = 0;
                for (size_t i = 0; i < vanillaVersions_.size(); ++i) {
                    if (vanillaVersions_[i] == "1.21.1") {
                        selectedVanillaIdx_ = static_cast<int>(i);
                        break;
                    }
                }
            }
        });
    });
}

void LauncherUI::FetchNeoForgeVersionsAsync(const std::string& mcVersion) {
    if (loadingNeoForge_ || mcVersion.empty()) return;
    loadingNeoForge_ = true;
    lastFetchedNfMc_ = mcVersion;
    neoforgeVersions_.clear();
    selectedNeoForgeIdx_ = 0;
    RunBgThread([this, mcVersion](std::stop_token st) {
        auto list = installer::FetchNeoForgeVersions(mcVersion, st);
        if (st.stop_requested()) return;
        tasks_.PostUiEvent([this, mcVersion, list = std::move(list)]() {
            loadingNeoForge_ = false;
            if (lastFetchedNfMc_ == mcVersion) {
                neoforgeVersions_ = list;
                selectedNeoForgeIdx_ = 0;
            }
        });
    });
}

void LauncherUI::ScanExternalPacksAsync() {
    if (scanningExternal_) return;
    scanningExternal_ = true;
    detectedExternal_.clear();
    selectedExternalIdx_ = -1;
    RunBgThread([this](std::stop_token st) {
        auto found = importer::ScanExternalLaunchers();
        if (st.stop_requested()) return;
        tasks_.PostUiEvent([this, found = std::move(found)]() {
            scanningExternal_ = false;
            detectedExternal_ = found;
            if (!detectedExternal_.empty()) selectedExternalIdx_ = 0;
        });
    });
}

void LauncherUI::CheckForUpdatesAsync(bool manualNotify) {
    const std::string url = core::Trim(
        config_.updateManifestUrl.empty() ? app::kDefaultUpdateManifestUrl : config_.updateManifestUrl);
    if (url.empty()) {
        if (manualNotify) ShowToast(i18n::Tr("Адрес обновлений не указан", "Update URL not set"), i18n::Tr("Заполните ссылку на update_manifest.json ниже.", "Enter the update_manifest.json URL below."));
        return;
    }
    if (checkingUpdate_) return;
    checkingUpdate_ = true;
    RunBgThread([this, url, manualNotify](std::stop_token st) {
        auto upd = updater::CheckForUpdate(url, app::kAppVersion, st);
        if (st.stop_requested()) return;
        tasks_.PostUiEvent([this, upd = std::move(upd), manualNotify]() {
            checkingUpdate_ = false;
            if (upd.has_value()) {
                pendingUpdate_ = upd;
                activeModal_ = ActiveModal::UpdateAvailable;
            } else if (manualNotify) {
                ShowToast(i18n::Tr("Обновлений нет", "Up to date"), std::string(i18n::Tr("Установлена последняя версия ", "Latest version installed: ")) + app::kAppVersionDisplay);
            }
        });
    });
}

void LauncherUI::RefreshDetectedAdapters() {
    detectedAdapters_ = net::DetectNetworkAdapters();
    if (!detectedAdapters_.empty()) {
        if (selectedAdapterIdx_ < 0 || selectedAdapterIdx_ >= static_cast<int>(detectedAdapters_.size())) {
            selectedAdapterIdx_ = 0;
        }
        CopyToBuf(easyShareIpBuf_, sizeof(easyShareIpBuf_), detectedAdapters_[selectedAdapterIdx_].ip);
    } else {
        selectedAdapterIdx_ = -1;
        CopyToBuf(easyShareIpBuf_, sizeof(easyShareIpBuf_), "127.0.0.1");
    }
}

void LauncherUI::TriggerLaunchSelected(bool skipNetworkSync) {
    auto* instPtr = GetSelectedInstance();
    if (!instPtr || tasks_.IsBusy() || gameLauncher_.IsGameRunning()) return;

    config_.playerName = core::Trim(bottomNickBuf_);
    if (config_.playerName.empty()) {
        config_.playerName = "Player";
        CopyToBuf(bottomNickBuf_, sizeof(bottomNickBuf_), config_.playerName);
    }
    SaveConfig();

    config::LauncherConfig cfgCopy = config_;
    const config::InstanceConfig instCopy = *instPtr;
    const fs::path sharedDir = config::GetSharedDir(rootDir_);
    const fs::path instDir = config::GetInstanceDir(rootDir_, instCopy);
    const std::string configuredJava = cfgCopy.EffectiveJavaPath(instCopy);
    const std::string javaPath = config::SelectBestJavaForInstance(cfgCopy, instCopy, detectedJavas_);
    if (javaPath != configuredJava && instCopy.customJavaPath.empty()) {
        cfgCopy.javaPath = javaPath;
        ShowToast(i18n::Tr("Автовыбор Java", "Auto-selected Java"), std::string(i18n::Tr("Для Minecraft ", "Picked a compatible Java runtime for Minecraft ")) + instCopy.mcVersion + i18n::Tr(" выбрана подходящая Java.", "."));
    }

    if (instCopy.kind == config::InstanceKind::Network && !skipNetworkSync) {
        syncStatuses_[instCopy.id] = config::SyncStatus::Syncing;
    }

    tasks_.StartTask(std::string(i18n::Tr("Подготовка ", "Preparing ")) + instCopy.name, [this, cfgCopy, instCopy, sharedDir, instDir, javaPath, skipNetworkSync](core::TaskManager& tm, std::stop_token st) {
        config::InstanceConfig updatedInst = instCopy;
        const bool doSync = (instCopy.kind == config::InstanceKind::Network && !instCopy.manifestUrl.empty() && !skipNetworkSync);

        if (doSync) {
            tm.SetProgress(0.02f, i18n::Tr("Проверка файлов сборки...", "Checking modpack files..."));
            const auto fetched = sync::FetchManifest(instCopy.manifestUrl, instCopy.authToken, st);
            if (!fetched.ok) {
                const bool hasLocalMods = (CountInstalledMods(instDir) > 0);
                tm.PostUiEvent([this, id = instCopy.id, err = fetched.error, hasLocalMods]() {
                    syncStatuses_[id] = config::SyncStatus::Error;
                    if (hasLocalMods) {
                        offlinePromptError_ = err;
                        activeModal_ = ActiveModal::OfflineLaunchPrompt;
                    } else {
                        ShowToast(i18n::Tr("Ошибка манифеста", "Manifest error"), err, true);
                    }
                });
                return;
            }
            updatedInst.mcVersion = fetched.manifest.mcVersion;
            updatedInst.loader = fetched.manifest.loader;
            updatedInst.loaderVersion = fetched.manifest.loaderVersion;
            updatedInst.packVersion = fetched.manifest.version;
            updatedInst.lastSyncTime = core::FormatTimestampNow();

            const auto plan = sync::ComputeSyncPlan(instDir, fetched.manifest, st);
            if (st.stop_requested()) return;

            const auto syncRes = sync::ExecuteSyncPlan(
                instDir, plan, instCopy.authToken,
                [&](float p, const std::string& txt) { tm.SetProgress(p * 0.35f, txt); }, st);
            if (!syncRes.ok) {
                tm.PostUiEvent([this, id = instCopy.id, err = syncRes.error]() {
                    syncStatuses_[id] = config::SyncStatus::Error;
                    ShowToast(i18n::Tr("Ошибка обновления", "Update error"), err, true);
                });
                return;
            }
            tm.PostUiEvent([this, updatedInst]() {
                if (auto* target = config_.FindInstance(updatedInst.id)) {
                    target->mcVersion = updatedInst.mcVersion;
                    target->loader = updatedInst.loader;
                    target->loaderVersion = updatedInst.loaderVersion;
                    target->packVersion = updatedInst.packVersion;
                    target->lastSyncTime = updatedInst.lastSyncTime;
                    SaveConfig();
                }
                syncStatuses_[updatedInst.id] = config::SyncStatus::Ready;
            });
        }

        if (st.stop_requested()) return;

        const float baseP = doSync ? 0.35f : 0.0f;
        const float spanP = 1.0f - baseP;
        config::LauncherConfig launchCfg = cfgCopy;
        std::string effectiveJavaPath = javaPath;
        if (instCopy.customJavaPath.empty()) {
            const auto javaRes = installer::EnsureJavaRuntime(
                sharedDir, updatedInst.mcVersion, effectiveJavaPath,
                [&](float p, const std::string& txt) { tm.SetProgress(baseP + p * (spanP * 0.25f), txt); }, st);
            if (!javaRes.ok) {
                tm.PostUiEvent([this, err = javaRes.error]() {
                    ShowToast(i18n::Tr("Ошибка Java", "Java error"), err, true);
                });
                return;
            }
            effectiveJavaPath = javaRes.javaPath;
            launchCfg.javaPath = effectiveJavaPath;
            if (javaRes.downloaded) {
                tm.PostUiEvent([this, jpath = effectiveJavaPath]() {
                    detectedJavas_ = config::DetectJavaInstallations();
                    ShowToast(i18n::Tr("Java установлена", "Java installed"), jpath);
                });
            }
        }

        if (st.stop_requested()) return;

        const float installBaseP = baseP + (instCopy.customJavaPath.empty() ? (spanP * 0.25f) : 0.0f);
        const float installSpanP = 1.0f - installBaseP;
        const auto installRes = installer::EnsureInstalled(
            sharedDir, updatedInst, effectiveJavaPath,
            [&](float p, const std::string& txt) { tm.SetProgress(installBaseP + p * installSpanP, txt); }, st);

        if (!installRes.ok) {
            tm.PostUiEvent([this, err = installRes.error]() {
                ShowToast(i18n::Tr("Ошибка установки", "Install error"), err, true);
            });
            return;
        }
        if (st.stop_requested()) return;

        // Auto-manage optional Offline-LAN helper mod (LAN Server Properties) for NeoForge 1.21.1
        installer::SyncOfflineLanHelperMod(sharedDir, instDir, updatedInst, launchCfg.offlineLanEnabled, st);
        if (st.stop_requested()) return;

        tm.SetProgress(1.0f, i18n::Tr("Запуск игры...", "Launching game..."));
        launcher::LaunchOptions opts{launchCfg, updatedInst, sharedDir, instDir};
        const auto statsBefore = stats::LoadInstanceStats(instDir);

        const bool started = gameLauncher_.StartGame(
            opts, installRes.effectiveVersionJson,
            [this, updatedInst, statsBefore, minimize = cfgCopy.minimizeToTrayOnLaunch]() {
                discord_.SetPlayingActivity(updatedInst.name, updatedInst.LoaderBadge(), statsBefore.totalPlaytimeSeconds);
                if (minimize) {
                    tasks_.PostUiEvent([this]() {
                        ShowToast(i18n::Tr("Запуск Minecraft", "Launching Minecraft"), i18n::Tr("Лаунчер свернётся в трей, как только откроется окно игры.", "Launcher will minimize to tray once the game window opens."));
                    });
                }
            },
            [this, instDir, minimize = cfgCopy.minimizeToTrayOnLaunch](const launcher::GameExitInfo& exitInfo) {
                if (minimize && callbacks_.restoreFromTray) {
                    tasks_.PostUiEvent([this]() { callbacks_.restoreFromTray(); });
                }
                std::optional<stats::CrashDiagnosis> diag;
                if (exitInfo.crashed && !exitInfo.launchFailed) {
                    diag = stats::AnalyzeCrash(instDir, exitInfo.exitCode);
                }
                tasks_.PostUiEvent([this, exitInfo, diag = std::move(diag)]() {
                    RefreshSelectedInstanceData();
                    if (exitInfo.launchFailed) {
                        ShowToast(i18n::Tr("Не удалось запустить игру", "Failed to launch game"), exitInfo.error, true);
                    } else if (exitInfo.crashed && diag.has_value()) {
                        lastCrashDiagnosis_ = diag;
                        ShowToast(i18n::Tr("Игра завершилась с ошибкой", "Game crashed"),
                                  diag->title + i18n::Tr(" — нажмите, чтобы посмотреть причину", " — click to view details"),
                                  true, true);
                    } else {
                        ShowToast(i18n::Tr("Сессия завершена", "Session finished"), std::string(i18n::Tr("Наиграно за сессию: ", "Session time: ")) + i18n::FormatDurationLocalized(exitInfo.durationSeconds));
                    }
                });
            },
            [this, minimize = cfgCopy.minimizeToTrayOnLaunch]() {
                if (minimize && callbacks_.minimizeToTray) {
                    tasks_.PostUiEvent([this]() { callbacks_.minimizeToTray(); });
                }
            });

        if (!started) {
            tm.PostUiEvent([this]() { ShowToast(i18n::Tr("Игра уже запущена", "Game already running"), i18n::Tr("Закройте текущую сессию перед новым запуском.", "Close the current session before launching again."), true); });
        }
    });
}

std::string LauncherUI::BrowseForFolder(const std::string& title) {
    core::ScopedComInit com;
    IFileDialog* pfd = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd))) || !pfd) {
        return {};
    }
    DWORD opts = 0;
    pfd->GetOptions(&opts);
    pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    const std::wstring wTitle = core::Utf8ToWide(title);
    pfd->SetTitle(wTitle.c_str());

    std::string result;
    if (SUCCEEDED(pfd->Show(static_cast<HWND>(callbacks_.hwnd)))) {
        IShellItem* psi = nullptr;
        if (SUCCEEDED(pfd->GetResult(&psi)) && psi) {
            PWSTR path = nullptr;
            if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                result = core::WideToUtf8(path);
                CoTaskMemFree(path);
            }
            psi->Release();
        }
    }
    pfd->Release();
    return result;
}

void LauncherUI::OpenPathInShell(const fs::path& path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        ShowToast(i18n::Tr("Файл не найден", "File not found"), i18n::Tr("Путь ещё не создан.", "Path does not exist yet."), true);
        return;
    }
    ShellExecuteW(static_cast<HWND>(callbacks_.hwnd), L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void LauncherUI::TickBackground() {
    tasks_.DrainUiEvents();
    metaTasks_.DrainUiEvents();
    PruneFinishedBgThreads();
}

void LauncherUI::Render() {
    TickBackground();

    // Deferred theme switch prevents single-frame mixed light/dark flash!
    if (!pendingThemeId_.empty()) {
        config_.themeId = pendingThemeId_;
        pendingThemeId_.clear();
        ApplyCurrentTheme();
        EnsureActiveTexturesLoaded(CurrentTheme());
        if (!showOnboarding_ || onboardingExiting_) SaveConfig();
    }

    const ImGuiIO& io = ImGui::GetIO();
    anim_.BeginFrame(io.DeltaTime);

    const ThemeConfig& t = CurrentTheme();
    const ImVec2 disp = io.DisplaySize;

    if (showOnboarding_ && !onboardingExiting_) {
        RenderOnboardingScreen(t, 1.0f, 0.0f);
        return;
    }

    // Clean TWO-PHASE transition: Phase 1 fades Onboarding out over solid bg; Phase 2 fades Main UI in cleanly!
    float mainAlpha = 1.0f;
    float mainSlideY = 0.0f;
    if (onboardingExiting_) {
        onboardingExitT_ = std::min(1.0f, onboardingExitT_ + io.DeltaTime / 0.56f);
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        bg->AddRectFilled(ImVec2(0, 0), disp, ToCol32(t.windowBg));
        if (onboardingExitT_ < 0.44f) {
            const float p1 = Animator::EaseOutCubic(onboardingExitT_ / 0.44f);
            RenderOnboardingScreen(t, 1.0f - p1, -p1 * 16.0f);
            return;
        }
        const float p2 = Animator::EaseOutCubic(std::clamp((onboardingExitT_ - 0.44f) / 0.56f, 0.0f, 1.0f));
        mainAlpha = p2;
        mainSlideY = (1.0f - p2) * 14.0f;
        if (onboardingExitT_ >= 1.0f) {
            showOnboarding_ = false;
            onboardingExiting_ = false;
            mainEnterT_ = 1.0f;
            CheckForUpdatesAsync(false);
        }
    } else {
        mainEnterT_ = std::min(1.0f, mainEnterT_ + io.DeltaTime / 0.28f);
        mainAlpha = Animator::EaseOutCubic(mainEnterT_);
    }

    workspaceFadeTimer_ = std::min(1.0f, workspaceFadeTimer_ + io.DeltaTime * 3.8f);
    if (toastTimer_ > 0.0f) toastTimer_ = std::max(0.0f, toastTimer_ - io.DeltaTime);

    if (funFacts_.size() > 1) {
        factTimer_ += io.DeltaTime;
        if (factTimer_ >= kFactRotateSeconds) {
            factTimer_ = 0.0f;
            currentFactIdx_ = (currentFactIdx_ + 1) % funFacts_.size();
        }
    }

    const float modalTarget = (activeModal_ != ActiveModal::None) ? 1.0f : 0.0f;
    modalAnim_ = anim_.Float(ImGui::GetID("##modal_anim"), modalTarget, 14.0f, 0.0f);

    constexpr float kSidebarW = 276.0f;
    constexpr float kBottomBarH = 84.0f;

    ImGui::SetNextWindowPos(ImVec2(0, mainSlideY));
    ImGui::SetNextWindowSize(disp);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, mainAlpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##Root", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar(); // Pop WindowPadding(0,0) IMMEDIATELY so tooltips keep crisp padding!

    ImDrawList* bgDl = ImGui::GetWindowDrawList();
    // Draw full-bleed 4K Showcase artwork across the ENTIRE window so sidebar blends seamlessly!
    if (t.isShowcase && activeBgTex_.IsValid()) {
        DrawShowcaseHeroBackground(bgDl, activeBgTex_, ImVec2(0, 0), disp, t);
    }
    DrawBackgroundDecor(bgDl, ImVec2(kSidebarW, 0), disp, t);

    RenderSidebar(t, kSidebarW, disp.y);
    RenderMainWorkspace(t, kSidebarW, disp.x - kSidebarW, disp.y - kBottomBarH);
    RenderBottomBar(t, kSidebarW, disp.x - kSidebarW, disp.y - kBottomBarH, kBottomBarH);

    ImGui::End();
    ImGui::PopStyleVar(); // Pop Alpha

    if (onboardingExiting_) {
        return;
    }

    RenderModals(t);
    RenderToast(t, disp, kBottomBarH);
}

void LauncherUI::RenderToast(const ThemeConfig& t, const ImVec2& disp, float bottomBarH) {
    if (toastTimer_ <= 0.0f || toastTitle_.empty()) return;

    const float fadeIn = std::clamp((toastDuration_ - toastTimer_) / 0.25f, 0.0f, 1.0f);
    const float fadeOut = std::clamp(toastTimer_ / 0.35f, 0.0f, 1.0f);
    const float alpha = std::min(fadeIn, fadeOut);
    const float slideX = (1.0f - Animator::EaseOutCubic(fadeIn)) * 36.0f;

    const float tw = 370.0f;
    const float th = toastBody_.empty() ? 50.0f : 68.0f;
    const ImVec2 tMin(disp.x - tw - 22.0f + slideX, disp.y - bottomBarH - th - 18.0f);

    ImGui::SetNextWindowPos(tMin);
    ImGui::SetNextWindowSize(ImVec2(tw, th));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 10));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, t.frameRounding);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 0.96f));
    ImGui::Begin("##ToastCard", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoFocusOnAppearing);

    const ImVec4 accent = toastIsError_ ? t.statusError : t.accentPrimary;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    const ImVec2 wm(wp.x + tw, wp.y + th);
    dl->AddRect(wp, wm, ToCol32(accent, 0.85f), t.frameRounding, ImDrawFlags_None, 1.2f);
    dl->AddRectFilled(ImVec2(wp.x + 1, wp.y + 8), ImVec2(wp.x + 5, wm.y - 8), ToCol32(accent), 2.0f);

    ImGui::SetCursorPos(ImVec2(16, 10));
    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.textPrimary, "%s", toastTitle_.c_str());
    ImGui::PopFont();

    if (!toastBody_.empty()) {
        ImGui::SetCursorPos(ImVec2(16, 32));
        ImGui::PushFont(fontSmall_);
        ImGui::PushTextWrapPos(tw - 38.0f);
        ImGui::TextColored(toastClickableCrash_ ? t.textAccent : t.textSecondary, "%s", toastBody_.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
    }

    // Close × button
    ImGui::SetCursorPos(ImVec2(tw - 28, 8));
    if (ImGui::InvisibleButton("##toast_close", ImVec2(20, 20))) {
        toastTimer_ = 0.0f;
    } else {
        const ImVec2 xm = ImGui::GetItemRectMin();
        dl->AddText(fontRegular_, fontRegular_->FontSize, ImVec2(xm.x + 5, xm.y + 1),
                    ToCol32(ImGui::IsItemHovered() ? t.textPrimary : t.textMuted), "×");
    }

    // Click anywhere on toast card to open crash diagnosis
    if (toastClickableCrash_ && lastCrashDiagnosis_.has_value()) {
        ImGui::SetCursorPos(ImVec2(0, 0));
        if (ImGui::InvisibleButton("##toast_open_crash", ImVec2(tw - 32, th))) {
            activeModal_ = ActiveModal::CrashReport;
            toastTimer_ = 0.0f;
        }
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}

void LauncherUI::RenderOnboardingScreen(const ThemeConfig& t, float alpha, float yOffset) {
    if (alpha <= 0.01f) return;
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0, yOffset));
    ImGui::SetNextWindowSize(disp);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##OnboardingRoot", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                 (onboardingExiting_ ? ImGuiWindowFlags_NoInputs : ImGuiWindowFlags_None));
    ImGui::PopStyleVar(); // Pop WindowPadding(0,0) immediately so tooltips keep crisp padding!

    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (t.isShowcase && activeBgTex_.IsValid()) {
        DrawShowcaseHeroBackground(dl, activeBgTex_, ImVec2(0, yOffset), ImVec2(disp.x, disp.y + yOffset), t);
    }
    DrawBackgroundDecor(dl, ImVec2(0, yOffset), ImVec2(disp.x, disp.y + yOffset), t);

    const float leftW = std::clamp(disp.x * 0.36f, 340.0f, 460.0f);
    dl->AddRectFilled(ImVec2(0, yOffset), ImVec2(leftW, disp.y + yOffset), ToCol32(t.sidebarBg, t.isShowcase ? 0.78f : 1.0f));
    dl->AddLine(ImVec2(leftW, yOffset), ImVec2(leftW, disp.y + yOffset), ToCol32(t.border, 0.8f), 1.0f);

    const ImVec2 logoMin(48.0f, disp.y * 0.24f + yOffset);
    const ImVec2 logoMax(logoMin.x + 72.0f, logoMin.y + 72.0f);
    if (t.enableGlow) DrawRadialGlow(dl, logoMin, logoMax, t.accentPrimary, 18.0f, 18.0f, 0.8f * alpha);
    DrawGradientRect(dl, logoMin, logoMax, t.accentPrimary, t.accentSecondary, 18.0f, alpha);
    DrawIconCube(dl, ImVec2(logoMin.x + 36.0f, logoMin.y + 36.0f), 40.0f, ToCol32(ImVec4(1, 1, 1, 1), alpha));

    const bool leftIsDark = t.isDark || (t.id == "astral_evolution");
    const ImVec4 leftText = leftIsDark ? ImVec4(0.96f, 0.97f, 1.0f, 1.0f) : t.textPrimary;
    const ImVec4 leftSub  = leftIsDark ? ImVec4(0.76f, 0.80f, 0.90f, 1.0f) : t.textSecondary;

    dl->AddText(fontTitle_, fontTitle_->FontSize, ImVec2(48.0f, logoMax.y + 28.0f), ToCol32(leftText, alpha), app::kAppName);
    dl->AddText(fontMono_, fontMono_->FontSize, ImVec2(48.0f, logoMax.y + 64.0f), ToCol32(leftSub, alpha), app::kAppVersionDisplay);

    const float featY = logoMax.y + 110.0f;
    const char* feats[3] = {
        i18n::Tr("•  Быстрый нативный запуск без браузеров", "•  Fast native startup with zero browser bloat"),
        i18n::Tr("•  Своя папка сборок отдельно от .minecraft", "•  Isolated modpack folder separate from .minecraft"),
        i18n::Tr("•  12 тем оформления, статистика и автообновления", "•  12 themes, live stats & auto-updates")
    };
    for (int i = 0; i < 3; ++i) {
        dl->AddText(fontRegular_, fontRegular_->FontSize, ImVec2(48.0f, featY + i * 32.0f), ToCol32(leftSub, alpha), feats[i]);
    }

    const float rightX = leftW + 44.0f;
    const float rightW = disp.x - leftW - 88.0f;

    // Top-right RU | EN language switcher!
    ImGui::SetCursorPos(ImVec2(disp.x - 146.0f, 36.0f));
    RenderLanguageSwitchPills(t, "ob_lang");

    ImGui::SetCursorPos(ImVec2(rightX, 42.0f));
    ImGui::PushFont(fontTitle_);
    ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Первоначальная настройка", "Initial Setup"));
    ImGui::PopFont();
    ImGui::SetCursorPosX(rightX);
    ImGui::TextColored(t.textSecondary, "%s", i18n::Tr("Пара секунд — и всё будет готово к запуску Minecraft.", "Just a few seconds and you're ready to play."));

    ImGui::SetCursorPos(ImVec2(rightX, 114.0f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##ob_body", ImVec2(rightW, disp.y - 204.0f), false);

    ImGui::TextUnformatted(i18n::Tr("Никнейм игрока", "Player Nickname"));
    ImGui::SetNextItemWidth(std::min(420.0f, rightW - 20.0f));
    ImGui::InputTextWithHint("##ob_nick", i18n::Tr("Например, Steve", "e.g. Steve"), playerNameBuf_, sizeof(playerNameBuf_));

    // Sleek external launcher nickname suggestion banner!
    if (!externalNicknames_.empty() && !nickBannerDismissed_) {
        const auto& sug = externalNicknames_[suggestedNickIdx_ % externalNicknames_.size()];
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(t.accentPrimary.x, t.accentPrimary.y, t.accentPrimary.z, 0.10f));
        ImGui::PushStyleColor(ImGuiCol_Border, t.borderAccent);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 10));
        ImGui::BeginChild("##ob_nick_sug", ImVec2(std::min(520.0f, rightW - 20.0f), 0),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::TextWrapped(i18n::Tr("В лаунчере «%s» у вас был ник «%s». Хотите использовать его?",
                                    "Found nickname \"%s\" in %s. Use it here?"),
                           i18n::IsEn() ? sug.nickname.c_str() : sug.launcherName.c_str(),
                           i18n::IsEn() ? sug.launcherName.c_str() : sug.nickname.c_str());
        ImGui::Spacing();
        if (ImGui::Button(i18n::Tr("Использовать##ob_use_nick", "Use it##ob_use_nick"), ImVec2(128, 28))) {
            CopyToBuf(playerNameBuf_, sizeof(playerNameBuf_), sug.nickname);
            CopyToBuf(bottomNickBuf_, sizeof(bottomNickBuf_), sug.nickname);
            config_.playerName = sug.nickname;
            nickBannerDismissed_ = true;
            ShowToast(i18n::Tr("Ник перенесён", "Nickname imported"),
                      std::string(i18n::Tr("Установлен ник: ", "Set to: ")) + sug.nickname);
        }
        if (externalNicknames_.size() > 1) {
            ImGui::SameLine(0, 8);
            if (ImGui::Button(i18n::Tr("Другой##ob_next_nick", "Next##ob_next_nick"), ImVec2(84, 28))) {
                suggestedNickIdx_ = (suggestedNickIdx_ + 1) % externalNicknames_.size();
            }
        }
        ImGui::SameLine(0, 8);
        if (ImGui::Button(i18n::Tr("Нет##ob_skip_nick", "Skip##ob_skip_nick"), ImVec2(64, 28))) {
            nickBannerDismissed_ = true;
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
    }

    ImGui::Spacing();
    ImGui::Spacing();

    ImGui::TextUnformatted(i18n::Tr("Выделенная память (ОЗУ)", "Memory Allocation (RAM)"));
    static constexpr std::array<int, 5> kPresets = {4096, 6144, 8192, 12288, 16384};
    bool firstPreset = true;
    for (int mb : kPresets) {
        if (mb > systemRamMb_) continue;
        if (!firstPreset) ImGui::SameLine(0, 8);
        firstPreset = false;
        const bool active = (config_.defaultRamMb == mb);
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, t.accentPrimary);
        if (active) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
        char plabel[24];
        std::snprintf(plabel, sizeof(plabel), i18n::IsEn() ? "%d GB" : "%d ГБ", mb / 1024);
        if (ImGui::Button(plabel, ImVec2(66, 30))) {
            config_.defaultRamMb = mb;
        }
        if (active) ImGui::PopStyleColor(2);
    }
    ImGui::SetNextItemWidth(std::min(420.0f, rightW - 20.0f));
    ImGui::SliderInt("##ob_ram", &config_.defaultRamMb, 1024, systemRamMb_, i18n::IsEn() ? "%d MB" : "%d МБ");
    ImGui::PushFont(fontSmall_);
    ImGui::TextColored(t.textMuted, i18n::Tr("Всего в системе: %.1f ГБ ОЗУ", "Total system RAM: %.1f GB"),
                       static_cast<float>(systemRamMb_) / 1024.0f);
    ImGui::PopFont();
    ImGui::Spacing();
    ImGui::Spacing();

    ImGui::TextUnformatted(i18n::Tr("Путь к Java", "Java Path"));
    ImGui::SetNextItemWidth(std::min(520.0f, rightW - 20.0f));
    ImGui::InputText("##ob_java", javaPathBuf_, sizeof(javaPathBuf_));
    if (!detectedJavas_.empty()) {
        ImGui::SetNextItemWidth(std::min(520.0f, rightW - 20.0f));
        if (ImGui::BeginCombo("##ob_jcombo", i18n::Tr("Выбрать из найденных на ПК...", "Pick from detected Java runtimes..."))) {
            for (const auto& j : detectedJavas_) {
                if (ImGui::Selectable((j.label + " — " + j.path).c_str())) {
                    CopyToBuf(javaPathBuf_, sizeof(javaPathBuf_), j.path);
                }
            }
            ImGui::EndCombo();
        }
    }
    if (!externalJvmPresets_.empty()) {
        ImGui::Spacing();
        const auto& preset = externalJvmPresets_.front();
        const std::string btnText = std::string(i18n::Tr("Импортировать JVM-аргументы из ", "Import JVM args from ")) + preset.sourceLabel;
        if (ImGui::Button(btnText.c_str())) {
            if (!preset.jvmArgs.empty()) {
                config_.defaultJvmArgs = preset.jvmArgs;
                CopyToBuf(jvmArgsBuf_, sizeof(jvmArgsBuf_), preset.jvmArgs);
            }
            if (preset.ramMb >= 1024 && preset.ramMb <= systemRamMb_) {
                config_.defaultRamMb = preset.ramMb;
            }
            ShowToast(i18n::Tr("JVM-аргументы импортированы", "JVM args imported"), preset.sourceLabel);
        }
    }
    ImGui::Spacing();
    ImGui::Spacing();

    ImGui::TextUnformatted(i18n::Tr("Выберите тему (можно сменить позже в настройках)", "Pick a theme (you can change it anytime in Settings)"));
    ImGui::Spacing();
    RenderThemePickerGrid(t, rightW - 12.0f);

    ImGui::EndChild();
    ImGui::PopStyleColor();

    const float footY = disp.y - 76.0f;
    dl->AddLine(ImVec2(leftW + 1, footY - 12 + yOffset), ImVec2(disp.x, footY - 12 + yOffset), ToCol32(t.border, alpha), 1.0f);

    ImGui::SetCursorPos(ImVec2(rightX, footY + 6.0f));
    if (ImGui::Button(i18n::Tr("Пропустить", "Skip"), ImVec2(140, 42)) && !onboardingExiting_) {
        SaveConfig();
        onboardingExiting_ = true;
        onboardingExitT_ = 0.0f;
        mainEnterT_ = 0.0f;
    }

    ImGui::SetCursorPos(ImVec2(disp.x - 252.0f, footY + 6.0f));
    const ImVec2 contMin = ImGui::GetCursorScreenPos();
    const ImVec2 contMax(contMin.x + 208.0f, contMin.y + 42.0f);
    if (ImGui::InvisibleButton("##ob_continue", ImVec2(208.0f, 42.0f)) && !onboardingExiting_) {
        config_.playerName = core::Trim(playerNameBuf_);
        if (config_.playerName.empty()) config_.playerName = "Player";
        CopyToBuf(bottomNickBuf_, sizeof(bottomNickBuf_), config_.playerName);
        config_.javaPath = core::Trim(javaPathBuf_);
        SaveConfig();
        onboardingExiting_ = true;
        onboardingExitT_ = 0.0f;
        mainEnterT_ = 0.0f;
    }
    const bool cHov = ImGui::IsItemHovered();
    if (t.enableGlow) DrawRadialGlow(dl, contMin, contMax, t.accentPrimary, cHov ? 12.0f : 7.0f, t.playBtnRounding, 0.8f * alpha);
    DrawGradientRect(dl, contMin, contMax, t.accentPrimary, t.accentSecondary, t.playBtnRounding, alpha);
    const char* clbl = i18n::Tr("Продолжить", "Continue");
    const ImVec2 csz = fontBold_->CalcTextSizeA(fontBold_->FontSize, 200, 0, clbl);
    dl->AddText(fontBold_, fontBold_->FontSize, ImVec2(contMin.x + (208.0f - csz.x) * 0.5f, contMin.y + (42.0f - csz.y) * 0.5f),
                ToCol32(ImVec4(1, 1, 1, 1), alpha), clbl);

    ImGui::End();
    ImGui::PopStyleVar();
}

void LauncherUI::RenderThemePickerGrid(const ThemeConfig& active, float availW) {
    const auto& all = GetAllThemes();
    constexpr float kCardH = 56.0f;
    constexpr float kGap = 10.0f;
    const int cols = std::max(2, static_cast<int>((availW + kGap) / 188.0f));
    const float cardW = (availW - kGap * static_cast<float>(cols - 1)) / static_cast<float>(cols);

    auto drawSection = [&](const char* title, bool showcaseFilter) {
        ImGui::PushFont(fontBold_);
        ImGui::TextColored(active.textAccent, "%s", title);
        ImGui::PopFont();
        ImGui::Spacing();

        int col = 0;
        for (const auto& item : all) {
            if (item.isShowcase != showcaseFilter) continue;
            if (col > 0) ImGui::SameLine(0, kGap);

            const bool isSel = (item.id == config_.themeId);
            const ImVec2 pMin = ImGui::GetCursorScreenPos();
            const ImVec2 pMax(pMin.x + cardW, pMin.y + kCardH);
            ImGui::PushID(item.id.c_str());
            const bool clicked = ImGui::InvisibleButton("##thm", ImVec2(cardW, kCardH));
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();

            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (isSel && item.enableGlow) {
                DrawRadialGlow(dl, pMin, pMax, item.accentPrimary, 6.0f, item.frameRounding, 0.7f);
            }
            if (const Texture* thumb = GetThemeThumb(item)) {
                DrawCoverImage(dl, *thumb, pMin, pMax, 0.72f, item.frameRounding);
                dl->AddRectFilled(pMin, pMax, ToCol32(item.cardBg, item.isDark ? 0.56f : 0.62f), item.frameRounding);
            } else {
                dl->AddRectFilled(pMin, pMax, ToCol32(item.cardBg, 0.96f), item.frameRounding);
            }
            dl->AddRect(pMin, pMax,
                        ToCol32(isSel ? item.accentPrimary : (hovered ? active.accentPrimary : active.border)),
                        item.frameRounding, ImDrawFlags_None, isSel ? 2.0f : 1.0f);

            DrawGradientRect(dl, ImVec2(pMin.x + 10, pMin.y + 12), ImVec2(pMin.x + 16, pMax.y - 12),
                             item.accentPrimary, item.accentSecondary, 3.0f);

            const std::string nm = FitTextWithEllipsis(fontRegular_, item.name, cardW - 30.0f);
            dl->AddText(fontRegular_, fontRegular_->FontSize, ImVec2(pMin.x + 24, pMin.y + 10),
                        ToCol32(item.textPrimary), nm.c_str());
            dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(pMin.x + 24, pMin.y + 30),
                        ToCol32(item.textSecondary), item.isDark ? i18n::Tr("Тёмная", "Dark") : i18n::Tr("Светлая", "Light"));

            if (clicked) {
                pendingThemeId_ = item.id;
            }
            if (++col >= cols) col = 0;
        }
        ImGui::Spacing();
        ImGui::Spacing();
    };

    drawSection(i18n::Tr("Базовые темы", "Base Themes"), false);
    drawSection(i18n::Tr("Особенные темы (Showcase)", "Showcase Themes"), true);
}

void LauncherUI::RenderSidebar(const ThemeConfig& t, float width, float height) {
    ImGui::SetCursorPos(ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg,
                          ImVec4(t.sidebarBg.x, t.sidebarBg.y, t.sidebarBg.z, t.isShowcase ? 0.78f : 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::BeginChild("##Sidebar", ImVec2(width, height), false);

    const bool sideDark = t.isDark || (t.id == "astral_evolution");
    const ImVec4 sideText = sideDark ? ImVec4(0.96f, 0.97f, 1.0f, 1.0f) : t.textPrimary;
    const ImVec4 sideSub  = sideDark ? ImVec4(0.76f, 0.80f, 0.90f, 1.0f) : t.textSecondary;
    const ImVec4 sideMut  = sideDark ? ImVec4(0.58f, 0.62f, 0.75f, 1.0f) : t.textMuted;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 winPos = ImGui::GetWindowPos();
    dl->AddLine(ImVec2(winPos.x + width - 1, winPos.y), ImVec2(winPos.x + width - 1, winPos.y + height),
                ToCol32(t.border, 0.85f), 1.0f);

    // Original geometric cube logo badge
    {
        const ImVec2 logoMin(winPos.x + 18.0f, winPos.y + 18.0f);
        const ImVec2 logoMax(logoMin.x + 36.0f, logoMin.y + 36.0f);
        if (t.enableGlow) DrawRadialGlow(dl, logoMin, logoMax, t.accentPrimary, 8.0f, 9.0f, 0.55f);
        DrawGradientRect(dl, logoMin, logoMax, t.accentPrimary, t.accentSecondary, 9.0f);
        DrawIconCube(dl, ImVec2(logoMin.x + 18.0f, logoMin.y + 18.0f), 19.0f, IM_COL32_WHITE);

        dl->AddText(fontBold_, fontBold_->FontSize, ImVec2(winPos.x + 64.0f, winPos.y + 16.0f),
                    ToCol32(sideText), app::kAppName);
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(winPos.x + 64.0f, winPos.y + 37.0f),
                    ToCol32(sideMut), app::kAppVersionDisplay);
    }

    dl->AddLine(ImVec2(winPos.x + 18, winPos.y + 68), ImVec2(winPos.x + width - 18, winPos.y + 68),
                ToCol32(t.border, 0.65f), 1.0f);
    dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(winPos.x + 18, winPos.y + 78),
                ToCol32(sideMut), i18n::Tr("Сборки", "Instances"));

    // Compact quick-access icons in sidebar header: [versions folder] [? network guide]
    {
        const ImVec2 gMin(winPos.x + width - 42.0f, winPos.y + 73.0f);
        ImGui::SetCursorPos(ImVec2(width - 42.0f, 73.0f));
        if (ImGui::InvisibleButton("##side_guide", ImVec2(24, 24))) {
            activeModal_ = ActiveModal::NetworkGuide;
        }
        const bool gHov = ImGui::IsItemHovered();
        dl->AddRectFilled(gMin, ImVec2(gMin.x + 24, gMin.y + 24),
                          ToCol32(gHov ? t.accentPrimary : t.frameBg, gHov ? 0.25f : 0.40f), 6.0f);
        const ImVec2 qSz = fontBold_->CalcTextSizeA(fontBold_->FontSize, 24, 0, "?");
        dl->AddText(fontBold_, fontBold_->FontSize,
                    ImVec2(std::round(gMin.x + (24.0f - qSz.x) * 0.5f), std::round(gMin.y + (24.0f - qSz.y) * 0.5f - 1.0f)),
                    ToCol32(gHov ? t.accentPrimary : sideSub), "?");
        if (gHov) ShowStyledTooltip(t, fontSmall_, i18n::Tr("Гайд по сетевым сборкам", "Network modpack guide"));

        const ImVec2 vMin(winPos.x + width - 70.0f, winPos.y + 73.0f);
        ImGui::SetCursorPos(ImVec2(width - 70.0f, 73.0f));
        if (ImGui::InvisibleButton("##side_versions", ImVec2(24, 24))) {
            const fs::path verDir = config::GetSharedDir(rootDir_) / "versions";
            std::error_code ec;
            fs::create_directories(verDir, ec);
            OpenPathInShell(verDir);
        }
        const bool vHov = ImGui::IsItemHovered();
        dl->AddRectFilled(vMin, ImVec2(vMin.x + 24, vMin.y + 24),
                          ToCol32(vHov ? t.accentPrimary : t.frameBg, vHov ? 0.25f : 0.40f), 6.0f);
        DrawIconFolder(dl, ImVec2(vMin.x + 12, vMin.y + 12), 14.0f, ToCol32(vHov ? t.accentPrimary : sideSub));
        if (vHov) ShowStyledTooltip(t, fontSmall_, i18n::Tr("Открыть папку versions", "Open versions folder"));
    }

    // Transparent instance list with inner horizontal margin so rounded corners & glow NEVER clip!
    const bool shareRunning = shareServer_.IsRunning();
    const float shareChipH = shareRunning ? 32.0f : 0.0f;
    const float listTop = 102.0f;
    const float footerReserved = 198.0f + shareChipH;
    const float listHeight = std::max(80.0f, height - listTop - footerReserved);
    ImGui::SetCursorPos(ImVec2(6, listTop));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##InstList", ImVec2(width - 12, listHeight), false);

    float activeRelY = -1.0f;
    constexpr float kItemH = 60.0f;
    constexpr float kItemPadX = 8.0f;
    const float itemW = width - 12.0f - kItemPadX * 2.0f;
    const std::string runningId = gameLauncher_.RunningInstanceId();

    for (size_t i = 0; i < config_.instances.size(); ++i) {
        const auto& inst = config_.instances[i];
        const bool selected = (inst.id == config_.selectedInstanceId);
        const bool isRunning = (inst.id == runningId);
        if (selected) activeRelY = static_cast<float>(i) * (kItemH + 8.0f) + 4.0f;

        ImGui::SetCursorPos(ImVec2(kItemPadX, static_cast<float>(i) * (kItemH + 8.0f) + 4.0f));
        const ImVec2 itemMin = ImGui::GetCursorScreenPos();
        const ImVec2 itemMax(itemMin.x + itemW, itemMin.y + kItemH);

        ImGui::PushID(inst.id.c_str());
        const bool clicked = ImGui::InvisibleButton("##item", ImVec2(itemW, kItemH));
        const bool hovered = ImGui::IsItemHovered();
        if (clicked) SelectInstance(inst.id);

        if (ImGui::BeginPopupContextItem("##ctx")) {
            if (ImGui::MenuItem(i18n::Tr("Настроить / переименовать", "Configure / rename"))) {
                SelectInstance(inst.id);
                OpenEditInstanceModal(inst);
            }
            if (ImGui::MenuItem(i18n::Tr("Открыть папку сборки", "Open instance folder"))) {
                OpenPathInShell(config::GetInstanceDir(rootDir_, inst));
            }
            if (ImGui::MenuItem(i18n::Tr("Удалить из списка", "Remove from list"))) {
                SelectInstance(inst.id);
                activeModal_ = ActiveModal::ConfirmDelete;
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();

        ImDrawList* idl = ImGui::GetWindowDrawList();
        if (selected && t.enableGlow) {
            DrawRadialGlow(idl, itemMin, itemMax, t.accentPrimary, 5.0f, t.frameRounding, 0.45f);
        }
        if (selected || hovered) {
            const ImVec4 fill = selected
                ? ImVec4(t.accentPrimary.x, t.accentPrimary.y, t.accentPrimary.z, sideDark ? 0.24f : 0.14f)
                : ImVec4(t.accentPrimary.x, t.accentPrimary.y, t.accentPrimary.z, 0.08f);
            idl->AddRectFilled(itemMin, itemMax, ToCol32(fill), t.frameRounding);
            idl->AddRect(itemMin, itemMax,
                         ToCol32(selected ? t.borderAccent : t.border, selected ? 0.85f : 0.5f),
                         t.frameRounding, ImDrawFlags_None, 1.0f);
        }

        // Small rounded icon chip
        const ImVec2 chipMin(itemMin.x + 12.0f, itemMin.y + 16.0f);
        const ImVec2 chipMax(chipMin.x + 28.0f, chipMin.y + 28.0f);
        idl->AddRectFilled(chipMin, chipMax,
                           ToCol32(isRunning ? t.statusReady : t.accentPrimary, selected ? 0.22f : 0.12f),
                           6.0f);
        const ImU32 iconCol = ToCol32(isRunning ? t.statusReady : (selected ? t.accentPrimary : sideMut));
        if (inst.kind == config::InstanceKind::Network) DrawIconGlobe(idl, ImVec2(chipMin.x + 14, chipMin.y + 14), 15.0f, iconCol);
        else DrawIconCube(idl, ImVec2(chipMin.x + 14, chipMin.y + 14), 15.0f, iconCol);

        const std::string displayName = core::TruncateUtf8(inst.name, 16);
        idl->AddText(fontBold_, fontBold_->FontSize, ImVec2(itemMin.x + 48.0f, itemMin.y + 11.0f),
                     ToCol32(selected ? sideText : sideSub), displayName.c_str());
        const std::string shortSub = core::TruncateUtf8(inst.LoaderBadge(), 21);
        idl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(itemMin.x + 48.0f, itemMin.y + 33.0f),
                     ToCol32(sideMut), shortSub.c_str());

        if (isRunning) {
            idl->AddCircleFilled(ImVec2(itemMax.x - 12.0f, itemMin.y + 14.0f), 4.0f, ToCol32(t.statusReady), 12);
        }
    }

    if (activeRelY >= 0.0f) {
        const float animY = anim_.Float(ImGui::GetID("##sliding_bar"), activeRelY, 16.0f, activeRelY);
        const ImVec2 base = ImGui::GetWindowPos();
        const float scrollY = ImGui::GetScrollY();
        ImDrawList* idl = ImGui::GetWindowDrawList();
        idl->AddRectFilled(
            ImVec2(base.x + kItemPadX + 1.0f, base.y + animY - scrollY + 14.0f),
            ImVec2(base.x + kItemPadX + 4.5f, base.y + animY - scrollY + kItemH - 14.0f),
            ToCol32(t.accentPrimary), 2.0f);
    }

    if (config_.instances.empty()) {
        ImGui::SetCursorPos(ImVec2(14, 12));
        ImGui::PushStyleColor(ImGuiCol_Text, sideMut);
        ImGui::TextWrapped("%s", i18n::Tr("Пока нет сборок.\nСоздайте, подключите по сети или импортируйте ниже.",
                                          "No instances yet.\nCreate, join a network pack, or import below."));
        ImGui::PopStyleColor();
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();

    const float btnW = width - 28.0f;
    if (shareRunning) {
        const float chipY = height - 222.0f;
        ImGui::SetCursorPos(ImVec2(14, chipY));
        const ImVec2 cMin = ImGui::GetCursorScreenPos();
        const ImVec2 cMax(cMin.x + btnW, cMin.y + 28.0f);
        const bool chipClicked = ImGui::InvisibleButton("##share_status_chip", ImVec2(btnW, 28.0f));
        const bool chipHov = ImGui::IsItemHovered();
        dl->AddRectFilled(cMin, cMax, ToCol32(t.statusReady, chipHov ? 0.28f : 0.16f), 8.0f);
        dl->AddRect(cMin, cMax, ToCol32(t.statusReady, 0.72f), 8.0f, ImDrawFlags_None, 1.0f);
        dl->AddCircleFilled(ImVec2(cMin.x + 12.0f, cMin.y + 14.0f), 4.0f, ToCol32(t.statusReady), 12);
        char chipBuf[96];
        const auto sStats = shareServer_.GetStats();
        std::snprintf(chipBuf, sizeof(chipBuf),
                      i18n::IsEn() ? "Sharing :%d  (%zu)" : "Раздача :%d  (%zu)",
                      sStats.port, sStats.activeClients);
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMin.x + 22.0f, cMin.y + 7.0f),
                    ToCol32(sideText), chipBuf);
        if (chipHov) {
            ShowStyledTooltip(t, fontSmall_, i18n::Tr("Открыть управление раздачей", "Open pack sharing controls"));
        }
        if (chipClicked) {
            exportUiMode_ = 0;
            RefreshDetectedAdapters();
            activeModal_ = ActiveModal::ExportPack;
        }
    }
    float curY = height - 186.0f;

    auto sideBtn = [&](const char* id, const char* label,
                       const std::function<void(ImDrawList*, const ImVec2&, float, ImU32)>& iconFn,
                       bool accentIcon, float y) -> bool {
        ImGui::SetCursorPos(ImVec2(14, y));
        const ImVec2 bMin = ImGui::GetCursorScreenPos();
        const ImVec2 bMax(bMin.x + btnW, bMin.y + 38.0f);
        const bool pressed = ImGui::InvisibleButton(id, ImVec2(btnW, 38.0f));
        const bool hovered = ImGui::IsItemHovered();
        const ImVec4 bg = t.frostedButtons
            ? (sideDark
                ? ImVec4(0.05f, 0.07f, 0.14f, hovered ? 0.78f : 0.64f)
                : ImVec4(0.98f, 0.99f, 1.00f, hovered ? 0.92f : 0.80f))
            : (sideDark
                ? (hovered ? ImVec4(1, 1, 1, 0.14f) : ImVec4(1, 1, 1, 0.06f))
                : (hovered ? t.frameHoverBg : t.frameBg));
        dl->AddRectFilled(bMin, bMax, ToCol32(bg), t.frameRounding);
        if (t.frostedButtons) {
            dl->AddLine(ImVec2(bMin.x + t.frameRounding, bMin.y + 1.0f),
                        ImVec2(bMax.x - t.frameRounding, bMin.y + 1.0f),
                        sideDark ? IM_COL32(255, 255, 255, 36) : IM_COL32(255, 255, 255, 195), 1.0f);
        }
        dl->AddRect(bMin, bMax, ToCol32(hovered ? t.accentPrimary : t.border, 0.78f), t.frameRounding, ImDrawFlags_None, 1.0f);
        DrawButtonIconText(dl, fontRegular_, bMin, bMax, label, sideText,
                           iconFn, ToCol32(accentIcon ? t.accentPrimary : sideSub));
        return pressed;
    };

    if (sideBtn("##btn_add_local", i18n::Tr("Добавить сборку", "Add instance"), DrawIconPlus, true, curY)) {
        CopyToBuf(localNameBuf_, sizeof(localNameBuf_), i18n::Tr("Новая сборка", "New Instance"));
        localLoaderIdx_ = 0;
        activeModal_ = ActiveModal::CreateLocal;
        FetchVersionsAsync();
    }
    curY += 44.0f;
    if (sideBtn("##btn_add_net", i18n::Tr("Сетевая сборка", "Network pack"), DrawIconGlobe, true, curY)) {
        netUiMode_ = 0;
        easyNetInputBuf_[0] = '\0';
        netUrlBuf_[0] = '\0';
        netTokenBuf_[0] = '\0';
        previewManifest_.reset();
        netPreviewError_.clear();
        activeModal_ = ActiveModal::AddNetwork;
    }
    curY += 44.0f;
    if (sideBtn("##btn_import", i18n::Tr("Импорт сборки", "Import pack"), DrawIconImport, true, curY)) {
        importIncludeSaves_ = false;
        activeModal_ = ActiveModal::ImportPack;
        ScanExternalPacksAsync();
    }
    curY += 50.0f;
    dl->AddLine(ImVec2(winPos.x + 18, winPos.y + curY - 4), ImVec2(winPos.x + width - 18, winPos.y + curY - 4),
                ToCol32(t.border, 0.65f), 1.0f);
    if (sideBtn("##btn_settings", i18n::Tr("Настройки", "Settings"), DrawIconSettings, false, curY + 2)) {
        CopyToBuf(playerNameBuf_, sizeof(playerNameBuf_), config_.playerName);
        CopyToBuf(customUuidBuf_, sizeof(customUuidBuf_), config_.customUuid);
        CopyToBuf(javaPathBuf_, sizeof(javaPathBuf_), config_.javaPath);
        CopyToBuf(jvmArgsBuf_, sizeof(jvmArgsBuf_), config_.defaultJvmArgs);
        CopyToBuf(updateUrlBuf_, sizeof(updateUrlBuf_), config_.updateManifestUrl);
        activeModal_ = ActiveModal::Settings;
    }

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void LauncherUI::RenderMainWorkspace(const ThemeConfig& t, float x, float width, float height) {
    ImGui::SetCursorPos(ImVec2(x, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::BeginChild("##Workspace", ImVec2(width, height), false, ImGuiWindowFlags_NoScrollbar);

    const float fadeAlpha = Animator::EaseOutCubic(workspaceFadeTimer_);
    const float slideY = t.enableAnimations ? (1.0f - fadeAlpha) * 12.0f : 0.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, fadeAlpha);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();

    auto* inst = GetSelectedInstance();
    if (!inst) {
        const float cardW = std::min(580.0f, width - 80.0f);
        const float cardH = 264.0f;
        const ImVec2 pos((width - cardW) * 0.5f, (height - cardH) * 0.5f + slideY);
        const ImVec2 cMin(wp.x + pos.x, wp.y + pos.y);
        const ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);
        if (t.enableGlow) DrawRadialGlow(dl, cMin, cMax, t.accentPrimary, 14.0f, t.childRounding, 0.4f);
        DrawThemedSurface(dl, cMin, cMax, t.cardSurface, t, false, false, t.childRounding);
        if (t.isIndustrial) DrawCornerBrackets(dl, cMin, cMax, ToCol32(t.accentPrimary), 16.0f, 2.0f);

        const char* title = i18n::Tr("Добро пожаловать в Apex Native MC", "Welcome to Apex Native MC");
        const ImVec2 ts = fontTitle_->CalcTextSizeA(fontTitle_->FontSize, cardW - 40, 0, title);
        dl->AddText(fontTitle_, fontTitle_->FontSize, ImVec2(cMin.x + (cardW - ts.x) * 0.5f, cMin.y + 46), ToCol32(t.textAccent), title);
        const char* sub = i18n::Tr(
            "Создайте локальную сборку, подключите сетевую\nили импортируйте готовую из TLauncher / Prism Launcher.",
            "Create a local instance, join a network modpack,\nor import an existing one from TLauncher / Prism Launcher.");
        const ImVec2 ss = fontRegular_->CalcTextSizeA(fontRegular_->FontSize, cardW - 40, 0, sub);
        dl->AddText(fontRegular_, fontRegular_->FontSize, ImVec2(cMin.x + (cardW - ss.x) * 0.5f, cMin.y + 100), ToCol32(t.textSecondary), sub);

        ImGui::SetCursorPos(ImVec2(pos.x + 36, pos.y + 184));
        if (ThemedActionButton(dl, fontRegular_, "##w_new", i18n::Tr("Создать сборку", "Create"), ImVec2(162, 40), t, DrawIconPlus)) {
            CopyToBuf(localNameBuf_, sizeof(localNameBuf_), i18n::Tr("Моя сборка", "My Instance"));
            activeModal_ = ActiveModal::CreateLocal;
            FetchVersionsAsync();
        }
        ImGui::SameLine(0, 11);
        if (ThemedActionButton(dl, fontRegular_, "##w_net", i18n::Tr("Сетевая сборка", "Network pack"), ImVec2(162, 40), t, DrawIconGlobe)) {
            netUiMode_ = 0;
            easyNetInputBuf_[0] = '\0';
            netUrlBuf_[0] = '\0';
            netTokenBuf_[0] = '\0';
            previewManifest_.reset();
            netPreviewError_.clear();
            activeModal_ = ActiveModal::AddNetwork;
        }
        ImGui::SameLine(0, 11);
        if (ThemedActionButton(dl, fontRegular_, "##w_imp", i18n::Tr("Импортировать", "Import"), ImVec2(162, 40), t, DrawIconImport)) {
            importIncludeSaves_ = false;
            activeModal_ = ActiveModal::ImportPack;
            ScanExternalPacksAsync();
        }

        ImGui::PopStyleVar();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        return;
    }

    const float padX = 28.0f;
    const float contentW = width - padX * 2.0f;

    // ─── HERO HEADER ───────────────────────────────────────────
    {
        const float hdrY = 20.0f + slideY * 0.5f;
        const std::string titleStr = core::TruncateUtf8(inst->name, 34);
        dl->AddText(fontTitle_, fontTitle_->FontSize, ImVec2(wp.x + padX, wp.y + hdrY),
                    ToCol32(t.textPrimary), titleStr.c_str());

        const std::string badge = inst->LoaderBadge();
        const ImVec2 bSize = fontMono_->CalcTextSizeA(fontMono_->FontSize, 400, 0, badge.c_str());
        const ImVec2 bMin(wp.x + padX, wp.y + hdrY + 38.0f);
        const ImVec2 bMax(bMin.x + bSize.x + 20.0f, bMin.y + 26.0f);
        dl->AddRectFilled(bMin, bMax, ToCol32(t.accentPrimary, 0.16f), t.frameRounding);
        dl->AddRect(bMin, bMax, ToCol32(t.accentPrimary, 0.60f), t.frameRounding, ImDrawFlags_None, 1.0f);
        dl->AddText(fontMono_, fontMono_->FontSize, ImVec2(bMin.x + 10.0f, bMin.y + (26.0f - bSize.y) * 0.5f),
                    ToCol32(t.textAccent), badge.c_str());

        if (inst->kind == config::InstanceKind::Network && !inst->packVersion.empty()) {
            const std::string verStr = std::string(i18n::Tr("Версия пакета ", "Pack v")) + inst->packVersion;
            dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(bMax.x + 14.0f, bMin.y + 5.0f),
                        ToCol32(t.textSecondary), verStr.c_str());
        }

        const float editW = 128.0f;
        const float exportW = 160.0f;
        const float delSz = 36.0f;
        const float rightX = width - padX - (editW + 8 + exportW + 8 + delSz);

        ImGui::SetCursorPos(ImVec2(rightX, hdrY + 8.0f));
        if (ThemedActionButton(dl, fontRegular_, "##hdr_edit", i18n::Tr("Изменить", "Edit"), ImVec2(editW, delSz), t, DrawIconEdit)) {
            OpenEditInstanceModal(*inst);
        }
        ImGui::SameLine(0, 8);
        if (ImGui::Button(i18n::Tr("Выложить сборку", "Export pack"), ImVec2(exportW, delSz))) {
            exportUiMode_ = 0;
            exportMode_ = 0;
            exportOutDirBuf_[0] = '\0';
            exportBaseUrlBuf_[0] = '\0';
            CopyToBuf(exportPackVerBuf_, sizeof(exportPackVerBuf_),
                      inst->packVersion.empty() ? "1.0.0" : inst->packVersion);
            exportServerMods_ = exporter::ScanInstanceModsForServer(config::GetInstanceDir(rootDir_, *inst));
            RefreshDetectedAdapters();
            activeModal_ = ActiveModal::ExportPack;
        }
        ImGui::SameLine(0, 8);
        const ImVec2 delPos = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##hdr_del", ImVec2(delSz, delSz))) {
            activeModal_ = ActiveModal::ConfirmDelete;
        }
        const bool delHov = ImGui::IsItemHovered();
        DrawThemedSurface(dl, delPos, ImVec2(delPos.x + delSz, delPos.y + delSz), t.buttonSurface, t, delHov, false, t.frameRounding);
        if (delHov) dl->AddRectFilled(delPos, ImVec2(delPos.x + delSz, delPos.y + delSz), ToCol32(t.statusError, 0.22f), t.frameRounding);
        DrawIconTrash(dl, ImVec2(delPos.x + delSz * 0.5f, delPos.y + delSz * 0.5f), 16.0f,
                      ToCol32(delHov ? t.statusError : t.textSecondary));
        if (delHov) ShowStyledTooltip(t, fontSmall_, i18n::Tr("Удалить сборку", "Delete instance"));
    }

    auto drawCard = [&](float cx, float cy, float cw, float ch, bool accentCorners) {
        const ImVec2 cMin(wp.x + cx, wp.y + cy + slideY);
        const ImVec2 cMax(cMin.x + cw, cMin.y + ch);
        if (t.enableGlow && accentCorners) DrawRadialGlow(dl, cMin, cMax, t.accentPrimary, 8.0f, t.childRounding, 0.28f);
        DrawThemedSurface(dl, cMin, cMax, t.cardSurface, t, false, false, t.childRounding);
        if (accentCorners && t.isIndustrial) DrawCornerBrackets(dl, cMin, cMax, ToCol32(t.accentPrimary, 0.90f), 12.0f, 1.8f);
        return std::pair<ImVec2, ImVec2>(cMin, cMax);
    };

    // ─── ROW 1: 3 PRIMARY CARDS ────────────────────────────────
    const float row1Y = 98.0f;
    const float gap = 12.0f;
    const float cardW = (contentW - gap * 2.0f) / 3.0f;
    const float cardH = 192.0f;

    // Card 1: Память (hover tooltip!)
    {
        auto [cMin, cMax] = drawCard(padX, row1Y, cardW, cardH, true);
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMin.x + 16, cMin.y + 12), ToCol32(t.textSecondary), i18n::Tr("Память", "Memory"));
        const int ramMb = config_.EffectiveRamMb(*inst);
        const float targetFrac = std::clamp(static_cast<float>(ramMb) / static_cast<float>(std::max(1, systemRamMb_)), 0.05f, 1.0f);
        const float animFrac = anim_.Float(ImGui::GetID("##ram_gauge"), targetFrac, 10.0f, targetFrac);
        char ramStr[48], sysStr[64];
        std::snprintf(ramStr, sizeof(ramStr), i18n::IsEn() ? "%.1f GB" : "%.1f ГБ", static_cast<float>(ramMb) / 1024.0f);
        std::snprintf(sysStr, sizeof(sysStr), i18n::IsEn() ? "of %.1f GB RAM" : "из %.1f ГБ ОЗУ", static_cast<float>(systemRamMb_) / 1024.0f);

        if (!t.isIndustrial) {
            const ImVec2 center(cMin.x + cardW * 0.5f, cMin.y + 82.0f);
            if (t.enableGlow) dl->AddCircleFilled(center, 52.0f, ToCol32(t.accentGlow, 0.32f), 40);
            DrawRingGauge(dl, center, 44.0f, 8.5f, animFrac, t.accentPrimary, t.accentSecondary, t.frameBg);
            const ImVec2 rsz = fontBold_->CalcTextSizeA(fontBold_->FontSize, 120, 0, ramStr);
            dl->AddText(fontBold_, fontBold_->FontSize, ImVec2(center.x - rsz.x * 0.5f, center.y - rsz.y * 0.5f), ToCol32(t.textPrimary), ramStr);
            const ImVec2 ssz = fontSmall_->CalcTextSizeA(fontSmall_->FontSize, 160, 0, sysStr);
            dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(center.x - ssz.x * 0.5f, cMin.y + 131), ToCol32(t.textSecondary), sysStr);
        } else {
            dl->AddText(fontTitle_, fontTitle_->FontSize, ImVec2(cMin.x + 16, cMin.y + 38), ToCol32(t.textAccent), ramStr);
            dl->AddText(fontRegular_, fontRegular_->FontSize, ImVec2(cMin.x + 16, cMin.y + 74), ToCol32(t.textSecondary), sysStr);
            DrawSegmentedBar(dl, ImVec2(cMin.x + 16, cMin.y + 106), ImVec2(cMax.x - 16, cMin.y + 124),
                             animFrac, t.accentPrimary, t.frameBg, 15);
        }

        // Hover tooltip for RAM details
        ImGui::SetCursorPos(ImVec2(padX + 16, row1Y + 28 + slideY));
        ImGui::Dummy(ImVec2(cardW - 32, 114));
        if (ImGui::IsItemHovered()) {
            char tipBuf[160];
            std::snprintf(tipBuf, sizeof(tipBuf),
                          i18n::Tr("Выделено: %d МБ\nВсего ОЗУ: %d МБ (%.0f%%)", "Allocated: %d MB\nTotal RAM: %d MB (%.0f%%)"),
                          ramMb, systemRamMb_, 100.0 * ramMb / std::max(1, systemRamMb_));
            ShowStyledTooltip(t, fontSmall_, tipBuf);
        }

        ImGui::SetCursorPos(ImVec2(padX + 16, row1Y + cardH - 42 + slideY));
        const float halfBw = (cardW - 40.0f) * 0.5f;
        if (ImGui::Button(i18n::Tr("-512 МБ", "-512 MB"), ImVec2(halfBw, 30))) {
            const int next = std::max(1024, ramMb - 512);
            if (inst->ramMb > 0) inst->ramMb = next; else config_.defaultRamMb = next;
            SaveConfig();
        }
        ImGui::SameLine(0, 8);
        if (ImGui::Button(i18n::Tr("+512 МБ", "+512 MB"), ImVec2(halfBw, 30))) {
            const int next = std::min(systemRamMb_, ramMb + 512);
            if (inst->ramMb > 0) inst->ramMb = next; else config_.defaultRamMb = next;
            SaveConfig();
        }
    }

    // Card 2: Сборка
    {
        const float cx = padX + cardW + gap;
        auto [cMin, cMax] = drawCard(cx, row1Y, cardW, cardH, false);
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMin.x + 16, cMin.y + 12), ToCol32(t.textSecondary), i18n::Tr("Сборка", "Instance"));

        const bool isRunning = (gameLauncher_.IsGameRunning() && gameLauncher_.RunningInstanceId() == inst->id);
        const bool isLocal = (inst->kind == config::InstanceKind::Local);
        const auto stIt = syncStatuses_.find(inst->id);
        const auto stVal = (stIt != syncStatuses_.end()) ? stIt->second : config::SyncStatus::Unknown;
        const std::string stText = StatusLabel(stVal, isRunning, isLocal);
        const ImVec4 stCol = StatusColor(stVal, isRunning, isLocal, t);

        const ImVec2 stSz = fontSmall_->CalcTextSizeA(fontSmall_->FontSize, 200, 0, stText.c_str());
        const ImVec2 pMin(cMin.x + 16, cMin.y + 38);
        const ImVec2 pMax(pMin.x + stSz.x + 28, pMin.y + 26);
        dl->AddRectFilled(pMin, pMax, ToCol32(stCol, 0.16f), 13.0f);
        dl->AddRect(pMin, pMax, ToCol32(stCol, 0.65f), 13.0f, ImDrawFlags_None, 1.0f);
        dl->AddCircleFilled(ImVec2(pMin.x + 12, pMin.y + 13), 4.0f, ToCol32(stCol), 12);
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(pMin.x + 21, pMin.y + (26.0f - stSz.y) * 0.5f), ToCol32(stCol), stText.c_str());

        const std::string modLbl = std::to_string(currentExtras_.modCount) + i18n::Tr(" модов", " mods");
        dl->AddText(fontMetric_, fontMetric_->FontSize, ImVec2(cMin.x + 16, cMin.y + 74), ToCol32(t.textPrimary), modLbl.c_str());
        const std::string sub = std::string(i18n::Tr("Ресурспаков: ", "Resource packs: ")) + std::to_string(currentExtras_.resourcePackCount) +
                                i18n::Tr("  •  Миров: ", "  •  Worlds: ") + std::to_string(currentExtras_.worldCount);
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMin.x + 16, cMin.y + 106), ToCol32(t.textSecondary), sub.c_str());

        const float readyFrac = isRunning ? 1.0f : (stVal == config::SyncStatus::Outdated ? 0.55f : (stVal == config::SyncStatus::Error ? 0.15f : 1.0f));
        const ImVec2 sbMin(cMin.x + 16, cMin.y + 132);
        const ImVec2 sbMax(cMax.x - 16, cMin.y + 138);
        dl->AddRectFilled(sbMin, sbMax, ToCol32(t.frameBg, 0.7f), 3.0f);
        DrawShimmerBar(dl, sbMin, sbMax, readyFrac, stCol, t.accentPrimary, 3.0f,
                       static_cast<float>(ImGui::GetTime()), t.enableAnimations);

        ImGui::SetCursorPos(ImVec2(cx + 16, row1Y + cardH - 42 + slideY));
        if (isLocal) {
            if (ImGui::Button(i18n::Tr("Обновить данные", "Refresh stats"), ImVec2(cardW - 32, 30))) RefreshSelectedInstanceData();
        } else {
            if (ImGui::Button(i18n::Tr("Проверить обновления", "Check updates"), ImVec2(cardW - 32, 30)) && !tasks_.IsBusy()) TriggerNetworkStatusCheck(*inst);
        }
    }

    // Card 3: Активность (+ interactive hover chart!)
    {
        const float cx = padX + (cardW + gap) * 2.0f;
        auto [cMin, cMax] = drawCard(cx, row1Y, cardW, cardH, false);
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMin.x + 16, cMin.y + 12), ToCol32(t.textSecondary), i18n::Tr("Активность", "Activity"));

        const double stabPct = currentStats_.StabilityPercent();
        char pctStr[24];
        std::snprintf(pctStr, sizeof(pctStr), "%.0f%%", stabPct);
        const ImVec4 stabCol = stabPct >= 80.0 ? t.statusReady : (stabPct >= 50.0 ? t.statusWarning : t.statusError);
        DrawRingGauge(dl, ImVec2(cMax.x - 36, cMin.y + 40), 18.0f, 4.0f,
                      static_cast<float>(stabPct / 100.0), stabCol, t.accentPrimary, t.frameBg);
        const ImVec2 psz = fontSmall_->CalcTextSizeA(fontSmall_->FontSize, 60, 0, pctStr);
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMax.x - 36 - psz.x * 0.5f, cMin.y + 40 - psz.y * 0.5f), ToCol32(t.textPrimary), pctStr);

        dl->AddText(fontMetric_, fontMetric_->FontSize, ImVec2(cMin.x + 16, cMin.y + 36), ToCol32(t.textPrimary),
                    i18n::FormatDurationLocalized(currentStats_.totalPlaytimeSeconds).c_str());
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMin.x + 16, cMin.y + 66), ToCol32(t.textSecondary),
                    (std::string(i18n::Tr("Стабильность: ", "Stability: ")) + pctStr).c_str());

        std::vector<float> chartVals;
        for (const auto& s : currentStats_.recentSessions) {
            chartVals.push_back(std::max(1.0f, static_cast<float>(s.durationSeconds) / 60.0f));
        }
        int hoveredSession = -1;
        DrawSmoothAreaChart(dl, ImVec2(cMin.x + 16, cMin.y + 96), ImVec2(cMax.x - 16, cMax.y - 28),
                            chartVals, t.accentPrimary, t.accentSecondary, t.border,
                            ImGui::GetIO().MousePos, &hoveredSession);
        if (hoveredSession >= 0 && hoveredSession < static_cast<int>(currentStats_.recentSessions.size())) {
            const auto& rec = currentStats_.recentSessions[hoveredSession];
            const std::string tip =
                std::string(i18n::Tr("Сессия #", "Session #")) + std::to_string(hoveredSession + 1) + "\n" +
                rec.timestamp + "\n" +
                i18n::Tr("Длительность: ", "Duration: ") + i18n::FormatDurationLocalized(rec.durationSeconds) + "\n" +
                i18n::Tr("Итог: ", "Result: ") + (rec.crashed ? i18n::Tr("Сбой (краш)", "Crash") : i18n::Tr("Успешный выход", "Clean exit"));
            ShowStyledTooltip(t, fontSmall_, tip);
        }
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMin.x + 16, cMax.y - 21), ToCol32(t.textMuted),
                    chartVals.empty() ? i18n::Tr("График после первого запуска", "Chart appears after first launch")
                                      : i18n::Tr("Наведите на точку графика", "Hover a point for details"));
    }

    // ─── ROW 2: 4 KPI TILES (clean spacing + rounded pill bars) ─
    const float row2Y = row1Y + cardH + 12.0f;
    const float tileH = 78.0f;
    const float tileW = (contentW - gap * 3.0f) / 4.0f;

    auto drawKpiTile = [&](int idx, const char* label, const std::string& val, const std::string& sub,
                           float microFrac, const ImVec4& accent, const std::string& tooltip) {
        const float tx = padX + (tileW + gap) * static_cast<float>(idx);
        auto [cMin, cMax] = drawCard(tx, row2Y, tileW, tileH, false);
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMin.x + 16, cMin.y + 8), ToCol32(t.textMuted), label);
        dl->AddText(fontBold_, fontBold_->FontSize, ImVec2(cMin.x + 16, cMin.y + 26), ToCol32(t.textPrimary), core::TruncateUtf8(val, 16).c_str());
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMin.x + 16, cMin.y + 48), ToCol32(t.textSecondary), core::TruncateUtf8(sub, 24).c_str());
        if (microFrac >= 0.0f) {
            DrawPillBar(dl, ImVec2(cMin.x + 16, cMax.y - 10), ImVec2(cMax.x - 16, cMax.y - 6),
                        microFrac, accent, t.accentSecondary, t.frameBg);
        }
        if (!tooltip.empty()) {
            ImGui::SetCursorPos(ImVec2(tx, row2Y + slideY));
            ImGui::Dummy(ImVec2(tileW, tileH));
            if (ImGui::IsItemHovered()) ShowStyledTooltip(t, fontSmall_, tooltip);
        }
    };

    {
        const uint32_t totalL = currentStats_.TotalLaunches();
        const std::string lTip = currentStats_.lastCrashTime.empty()
            ? i18n::Tr("Крашей пока не зафиксировано.", "No crashes recorded yet.")
            : (std::string(i18n::Tr("Последний сбой: ", "Last crash: ")) + currentStats_.lastCrashTime);
        drawKpiTile(0, i18n::Tr("Запуски", "Launches"),
                    std::to_string(totalL) + i18n::Tr(" всего", " total"),
                    "OK: " + std::to_string(currentStats_.stableLaunches) + i18n::Tr(" • Сбои: ", " • Crashes: ") + std::to_string(currentStats_.crashCount),
                    static_cast<float>(currentStats_.StabilityPercent() / 100.0), t.statusReady, lTip);

        drawKpiTile(1, i18n::Tr("Размер сборки", "Pack Size"),
                    currentDiskSizeBytes_ > 0 ? core::FormatBytes(currentDiskSizeBytes_) : i18n::Tr("Расчёт...", "Calculating..."),
                    std::string(i18n::Tr("Конфигов: ", "Configs: ")) + std::to_string(currentExtras_.configCount),
                    currentDiskSizeBytes_ > 0 ? std::clamp(static_cast<float>(currentDiskSizeBytes_) / (10.0f * 1024 * 1024 * 1024), 0.05f, 1.0f) : 0.05f,
                    t.accentPrimary,
                    std::string(i18n::Tr("Модов: ", "Mods: ")) + std::to_string(currentExtras_.modCount) +
                    i18n::Tr("\nКонфигов: ", "\nConfigs: ") + std::to_string(currentExtras_.configCount) +
                    i18n::Tr("\nРесурспаков: ", "\nResource packs: ") + std::to_string(currentExtras_.resourcePackCount));

        uint64_t bestSess = 0;
        for (const auto& s : currentStats_.recentSessions) bestSess = std::max(bestSess, s.durationSeconds);
        drawKpiTile(2, i18n::Tr("Рекорд сессии", "Best Session"),
                    bestSess > 0 ? i18n::FormatDurationLocalized(bestSess) : "—",
                    currentTelemetry_.hasWorld ? (std::string(i18n::Tr("Мир: ", "World: ")) + currentTelemetry_.worldName) : i18n::Tr("Миров пока нет", "No worlds yet"),
                    bestSess > 0 ? std::clamp(static_cast<float>(bestSess) / 14400.0f, 0.08f, 1.0f) : -1.0f,
                    t.accentSecondary,
                    bestSess > 0 ? i18n::Tr("Самая длительная сессия в этой сборке.", "Longest session in this modpack.")
                                 : i18n::Tr("Запустите игру, чтобы начать учёт сессий.", "Launch Minecraft to start tracking sessions."));

        const std::string worldVal = currentTelemetry_.hasStats ? (std::to_string(currentTelemetry_.blocksMined) + i18n::Tr(" бл.", " blk")) : "—";
        const std::string worldSub = currentTelemetry_.hasStats ? (std::string(i18n::Tr("Путь: ", "Walk: ")) + FormatKmShort(currentTelemetry_.distanceWalkCm)) : i18n::Tr("Нет статистики", "No stats");
        const std::string wTip = currentTelemetry_.hasStats
            ? (std::string(i18n::Tr("Добыто блоков: ", "Blocks mined: ")) + std::to_string(currentTelemetry_.blocksMined) +
               i18n::Tr("\nПешком: ", "\nOn foot: ") + FormatKmShort(currentTelemetry_.distanceWalkCm) +
               i18n::Tr("\nВ полёте: ", "\nFlown: ") + FormatKmShort(currentTelemetry_.distanceFlyCm) +
               i18n::Tr("\nПо воде: ", "\nBy water: ") + FormatKmShort(currentTelemetry_.distanceWaterCm))
            : i18n::Tr("Зайдите в мир, чтобы собрать статистику.", "Join a world to collect stats.");
        drawKpiTile(3, i18n::Tr("Добыча в мире", "World Stats"), worldVal, worldSub,
                    currentTelemetry_.hasStats ? std::clamp(static_cast<float>(currentTelemetry_.blocksMined) / 150000.0f, 0.08f, 1.0f) : -1.0f,
                    t.accentPrimary, wTip);
    }

    // ─── ROW 3: HOT ACCESS (5 crisp buttons including Instance & versions!) ─
    const float hotY = row2Y + tileH + 12.0f;
    const float hotH = 74.0f;
    {
        auto [cMin, cMax] = drawCard(padX, hotY, contentW, hotH, false);
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMin.x + 16, cMin.y + 9), ToCol32(t.textSecondary), i18n::Tr("Быстрый доступ", "Quick Access"));
        constexpr int kHotCount = 5;
        constexpr float kHotGap = 8.0f;
        const float bw = (contentW - 32.0f - kHotGap * (kHotCount - 1)) / static_cast<float>(kHotCount);
        const float by = hotY + 32.0f + slideY;

        auto hotBtn = [&](const char* id, const char* label,
                          const std::function<void(ImDrawList*, const ImVec2&, float, ImU32)>& iconFn,
                          bool enabled, bool isCrash, const std::string& tip, int slot) -> bool {
            const float bx = padX + 16.0f + (bw + kHotGap) * static_cast<float>(slot);
            ImGui::SetCursorPos(ImVec2(bx, by));
            if (!enabled) {
                const ImVec2 bm = ImGui::GetCursorScreenPos();
                ImGui::Dummy(ImVec2(bw, 32.0f));
                if (ImGui::IsItemHovered() && !tip.empty()) ShowStyledTooltip(t, fontSmall_, tip);
                dl->AddRectFilled(bm, ImVec2(bm.x + bw, bm.y + 32.0f), ToCol32(t.frameBg, 0.35f), t.frameRounding);
                dl->AddRect(bm, ImVec2(bm.x + bw, bm.y + 32.0f), ToCol32(t.border, 0.5f), t.frameRounding, ImDrawFlags_None, 1.0f);
                DrawButtonIconText(dl, fontSmall_, bm, ImVec2(bm.x + bw, bm.y + 32.0f), label,
                                   t.textMuted, iconFn, ToCol32(t.textMuted));
                return false;
            }
            const bool clicked = ThemedActionButton(dl, fontSmall_, id, label, ImVec2(bw, 32.0f), t, iconFn, !isCrash);
            if (ImGui::IsItemHovered() && !tip.empty()) ShowStyledTooltip(t, fontSmall_, tip);
            return clicked;
        };

        const fs::path instDir = config::GetInstanceDir(rootDir_, *inst);
        const fs::path versionsDir = config::GetSharedDir(rootDir_) / "versions";
        if (hotBtn("##hot_inst", i18n::Tr("Папка сборки", "Instance"), DrawIconFolder, true, false,
                   core::PathToUtf8(instDir), 0)) {
            std::error_code ec;
            fs::create_directories(instDir, ec);
            OpenPathInShell(instDir);
        }
        if (hotBtn("##hot_mods", i18n::Tr("Папка mods", "Mods"), DrawIconCube, true, false,
                   core::PathToUtf8(instDir / "mods"), 1)) {
            std::error_code ec;
            fs::create_directories(instDir / "mods", ec);
            OpenPathInShell(instDir / "mods");
        }
        if (hotBtn("##hot_ver", i18n::Tr("Папка versions", "Versions"), DrawIconFolder, true, false,
                   core::PathToUtf8(versionsDir), 2)) {
            std::error_code ec;
            fs::create_directories(versionsDir, ec);
            OpenPathInShell(versionsDir);
        }
        if (hotBtn("##hot_log", i18n::Tr("Последний лог", "Latest log"), DrawIconFile, latestLogPath_.has_value(), false,
                   latestLogPath_.has_value() ? core::PathToUtf8(*latestLogPath_) : i18n::Tr("Лог latest.log ещё не создан", "latest.log not created yet"), 3)) {
            OpenPathInShell(*latestLogPath_);
        }
        if (hotBtn("##hot_crash", i18n::Tr("Крашлог", "Crashlog"), DrawIconCrash, latestCrashPath_.has_value(), true,
                   latestCrashPath_.has_value() ? core::PathToUtf8(*latestCrashPath_) : i18n::Tr("Крашей нет", "No crashes"), 4)) {
            OpenPathInShell(*latestCrashPath_);
        }
    }

    // ─── ROW 4: STYLED AUTO-ROTATING FUN-FACTS ─────────────────
    const float factY = hotY + hotH + 12.0f;
    const float factH = std::max(84.0f, height - factY - 16.0f);
    {
        auto [cMin, cMax] = drawCard(padX, factY, contentW, factH, true);

        const stats::FunFact fact = funFacts_.empty()
            ? stats::FunFact{i18n::Tr("Мир ждёт историй", "Worlds await"),
                             i18n::Tr("Зайдите в любой мир, чтобы здесь появились десятки живых фактов о вашей игре.",
                                      "Join any world to unlock dozens of live gameplay facts.")}
            : funFacts_[currentFactIdx_ % funFacts_.size()];

        float factAlpha = 1.0f;
        float factSlide = 0.0f;
        if (funFacts_.size() > 1) {
            if (factTimer_ < 0.45f) {
                const float k = Animator::EaseOutCubic(factTimer_ / 0.45f);
                factAlpha = k;
                factSlide = (1.0f - k) * 8.0f;
            } else if (factTimer_ > kFactRotateSeconds - 0.45f) {
                const float k = (kFactRotateSeconds - factTimer_) / 0.45f;
                factAlpha = k;
                factSlide = -(1.0f - k) * 6.0f;
            }
        }
        factAlpha = Animator::Clamp01(factAlpha);

        DrawGradientRect(dl, ImVec2(cMin.x + 16, cMin.y + 18), ImVec2(cMin.x + 20, cMax.y - 20),
                         t.accentPrimary, t.accentSecondary, 2.0f, factAlpha);

        const float waveW = 140.0f;
        const float waveX0 = cMax.x - waveW - 22.0f;
        const float waveMidY = cMin.y + factH * 0.48f;
        if (waveX0 > cMin.x + 320.0f) {
            ImVec2 prev(waveX0, waveMidY);
            const float tm = static_cast<float>(ImGui::GetTime());
            for (int i = 1; i <= 24; ++i) {
                const float fi = static_cast<float>(i) / 24.0f;
                const float px = waveX0 + fi * waveW;
                const float py = waveMidY + std::sin(fi * 7.0f + tm * 1.4f) * 12.0f * std::sin(fi * 3.14159f);
                dl->AddLine(prev, ImVec2(px, py), ToCol32(t.accentPrimary, 0.28f), 1.8f);
                prev = ImVec2(px, py);
            }
        }

        const float textX = cMin.x + 34.0f;
        const float baseY = cMin.y + std::max(12.0f, (factH - 48.0f) * 0.40f) + factSlide;
        dl->AddText(fontMetric_, fontMetric_->FontSize, ImVec2(textX, baseY), ToCol32(t.textAccent, factAlpha), fact.highlight.c_str());

        ImGui::SetCursorScreenPos(ImVec2(textX, baseY + 28.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(t.textSecondary.x, t.textSecondary.y, t.textSecondary.z, factAlpha));
        const float wrapRight = (waveX0 > cMin.x + 320.0f) ? (waveX0 - 20.0f) : (cMax.x - 24.0f);
        ImGui::PushTextWrapPos(wrapRight - wp.x);
        ImGui::TextUnformatted(fact.detail.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();

        if (funFacts_.size() > 1) {
            const float prog = std::clamp(factTimer_ / kFactRotateSeconds, 0.0f, 1.0f);
            DrawPillBar(dl, ImVec2(cMin.x + 16, cMax.y - 10), ImVec2(cMax.x - 16, cMax.y - 6),
                        prog, t.accentPrimary, t.accentSecondary, t.frameBg);
        }
    }

    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void LauncherUI::RenderBottomBar(const ThemeConfig& t, float x, float width, float y, float height) {
    ImGui::SetCursorPos(ImVec2(x, y));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(t.sidebarBg.x, t.sidebarBg.y, t.sidebarBg.z, t.isShowcase ? 0.86f : 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::BeginChild("##BottomBar", ImVec2(width, height), false, ImGuiWindowFlags_NoScrollbar);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    dl->AddLine(wp, ImVec2(wp.x + width, wp.y), ToCol32(t.border), 1.0f);

    const bool barDark = t.isDark || (t.id == "astral_evolution");
    const ImVec4 barSub = barDark ? ImVec4(0.76f, 0.80f, 0.90f, 1.0f) : t.textSecondary;

    dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(wp.x + 28, wp.y + 12), ToCol32(barSub), i18n::Tr("Никнейм", "Nickname"));
    ImGui::SetCursorPos(ImVec2(28, 32));
    ImGui::SetNextItemWidth(205.0f);
    if (ImGui::InputText("##player_nick", bottomNickBuf_, sizeof(bottomNickBuf_))) {
        config_.playerName = core::Trim(bottomNickBuf_);
    }

    const auto snap = tasks_.Snapshot();
    const auto* selInst = GetSelectedInstance();
    const bool hasInst = (selInst != nullptr);
    const bool isRunning = gameLauncher_.IsGameRunning();
    const bool isBusy = snap.busy;
    const bool showQuickOffline = hasInst && !isBusy && !isRunning &&
                                  selInst->kind == config::InstanceKind::Network &&
                                  currentExtras_.modCount > 0;
    const float offBtnW = showQuickOffline ? 114.0f : 0.0f;
    const float offGap = showQuickOffline ? 10.0f : 0.0f;

    const float playBtnW = 212.0f;
    const float progLeft = 256.0f;
    const float progW = std::max(80.0f, width - progLeft - playBtnW - offBtnW - offGap - 48.0f);
    const float nowSec = static_cast<float>(ImGui::GetTime());

    if (snap.busy) {
        smoothedProgress_ = anim_.Float(ImGui::GetID("##dl_prog"), snap.progress, 8.0f, 0.0f);
        const std::string status = snap.detail.empty() ? snap.title : snap.detail;
        dl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(wp.x + progLeft, wp.y + 20), ToCol32(barSub), status.c_str());

        const ImVec2 pMin(wp.x + progLeft, wp.y + 44);
        const ImVec2 pMax(wp.x + progLeft + progW, wp.y + 52);
        dl->AddRectFilled(pMin, pMax, ToCol32(t.frameBg), 4.0f);
        if (snap.indeterminate) {
            const float phase = std::fmod(nowSec * 0.75f, 1.0f);
            const float segW = progW * 0.30f;
            const float sx = pMin.x + (progW - segW) * (0.5f - 0.5f * std::cos(phase * 6.28318f));
            DrawGradientRect(dl, ImVec2(sx, pMin.y), ImVec2(sx + segW, pMax.y),
                             t.accentPrimary, t.accentSecondary, 4.0f);
        } else {
            DrawShimmerBar(dl, pMin, pMax, smoothedProgress_, t.accentPrimary, t.accentSecondary, 4.0f, nowSec, true);
            char pct[16];
            std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(smoothedProgress_ * 100.0f));
            dl->AddText(fontMono_, fontMono_->FontSize, ImVec2(pMax.x - 36, wp.y + 20), ToCol32(t.accentPrimary), pct);
        }
    } else if (gameLauncher_.IsGameRunning()) {
        const std::string txt = std::string(i18n::Tr("В игре • ", "Playing • ")) + i18n::FormatDurationLocalized(gameLauncher_.CurrentSessionSeconds());
        dl->AddCircleFilled(ImVec2(wp.x + progLeft + 6, wp.y + 44), 4.5f, ToCol32(t.statusReady), 12);
        dl->AddText(fontBold_, fontBold_->FontSize, ImVec2(wp.x + progLeft + 18, wp.y + 35), ToCol32(t.statusReady), txt.c_str());
    }

    if (showQuickOffline) {
        const float offX = width - playBtnW - 28.0f - offGap - offBtnW;
        ImGui::SetCursorPos(ImVec2(offX, 18.0f));
        const ImVec2 oMin = ImGui::GetCursorScreenPos();
        const ImVec2 oMax(oMin.x + offBtnW, oMin.y + 48.0f);
        const bool oPressed = ImGui::InvisibleButton("##OFFLINE_PLAY_BTN", ImVec2(offBtnW, 48.0f));
        const bool oHov = ImGui::IsItemHovered();
        DrawThemedSurface(dl, oMin, oMax, t.buttonSurface, t, oHov, oHov, t.playBtnRounding);
        const char* oLabel = i18n::Tr("Оффлайн", "Offline");
        const ImVec2 osz = fontRegular_->CalcTextSizeA(fontRegular_->FontSize, offBtnW - 12.0f, 0.0f, oLabel);
        dl->AddText(fontRegular_, fontRegular_->FontSize,
                    ImVec2(std::round(oMin.x + (offBtnW - osz.x) * 0.5f),
                           std::round(oMin.y + (48.0f - osz.y) * 0.5f - 0.5f)),
                    ToCol32(oHov ? t.textAccent : t.textPrimary), oLabel);
        if (oHov) {
            ShowStyledTooltip(t, fontSmall_, i18n::Tr(
                "Запустить локально без проверки обновлений и ожидания таймаута",
                "Launch locally without checking updates or waiting for timeout"));
        }
        if (oPressed) {
            TriggerLaunchSelected(true);
        }
    }

    ImGui::SetCursorPos(ImVec2(width - playBtnW - 28.0f, 18.0f));
    const ImVec2 bBase = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton("##PLAY_BTN", ImVec2(playBtnW, 48.0f));
    const bool hovered = ImGui::IsItemHovered() && (hasInst || isBusy || isRunning);
    const float lift = anim_.Float(ImGui::GetID("##play_lift"), hovered ? -2.0f : 0.0f, 18.0f, 0.0f);
    const ImVec2 bMin(bBase.x, bBase.y + lift);
    const ImVec2 bMax(bBase.x + playBtnW, bBase.y + 48.0f + lift);

    const ImVec4 cL = isBusy ? t.statusWarning : (isRunning ? t.statusError : t.accentPrimary);
    const ImVec4 cR = isBusy ? t.statusWarning : (isRunning ? t.statusError : t.accentSecondary);
    if (t.enableGlow || hovered) {
        const float pulse = t.enableAnimations ? (0.72f + 0.28f * std::sin(nowSec * 2.4f)) : 1.0f;
        DrawRadialGlow(dl, bMin, bMax, cL, hovered ? 14.0f : 9.0f, t.playBtnRounding, pulse * (hovered ? 1.0f : 0.72f));
    }
    DrawGradientRect(dl, bMin, bMax, cL, cR, t.playBtnRounding, (hasInst || isBusy || isRunning) ? 1.0f : 0.40f);

    const char* btnLabel = isBusy ? i18n::Tr("ОТМЕНА", "CANCEL")
                         : (isRunning ? i18n::Tr("ЗАКРЫТЬ ИГРУ", "STOP GAME")
                         : i18n::Tr("ИГРАТЬ", "PLAY"));
    const ImVec2 ls = fontBold_->CalcTextSizeA(fontBold_->FontSize, 200, 0, btnLabel);
    const ImVec2 icPos(bMin.x + (playBtnW - ls.x - 24.0f) * 0.5f + 6.0f, bMin.y + 24.0f);
    if (isBusy || isRunning) DrawIconStop(dl, icPos, 14.0f, IM_COL32_WHITE);
    else DrawIconPlay(dl, icPos, 14.0f, IM_COL32_WHITE);
    dl->AddText(fontBold_, fontBold_->FontSize, ImVec2(icPos.x + 16.0f, bMin.y + (48.0f - ls.y) * 0.5f), IM_COL32_WHITE, btnLabel);

    if (pressed) {
        if (isBusy) tasks_.Cancel();
        else if (isRunning) gameLauncher_.TerminateRunningGame();
        else if (hasInst) TriggerLaunchSelected();
    }

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void LauncherUI::RenderModals(const ThemeConfig& t) {
    if (activeModal_ == ActiveModal::None) {
        lastFocusedModal_ = ActiveModal::None;
        return;
    }
    if (modalAnim_ < 0.01f) return;

    const float eased = Animator::EaseOutCubic(modalAnim_);
    const float yOffset = (1.0f - eased) * 20.0f;
    const ImVec2 disp = ImGui::GetIO().DisplaySize;

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(disp);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.02f, 0.02f, 0.05f, 0.65f * eased));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::Begin("##ModalBackdrop", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                 ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    if (activeModal_ != lastFocusedModal_) {
        ImGui::SetNextWindowFocus();
        lastFocusedModal_ = activeModal_;
    }

    switch (activeModal_) {
        case ActiveModal::CreateLocal:     RenderModalCreateLocal(t, eased, yOffset); break;
        case ActiveModal::AddNetwork:      RenderModalAddNetwork(t, eased, yOffset); break;
        case ActiveModal::ImportPack:      RenderModalImportPack(t, eased, yOffset); break;
        case ActiveModal::ExportPack:      RenderModalExportPack(t, eased, yOffset); break;
        case ActiveModal::EditInstance:    RenderModalEditInstance(t, eased, yOffset); break;
        case ActiveModal::Settings:        RenderModalSettings(t, eased, yOffset); break;
        case ActiveModal::ConfirmDelete:   RenderModalConfirmDelete(t, eased, yOffset); break;
        case ActiveModal::UpdateAvailable: RenderModalUpdateAvailable(t, eased, yOffset); break;
        case ActiveModal::CrashReport:     RenderModalCrashReport(t, eased, yOffset); break;
        case ActiveModal::NetworkGuide:        RenderModalNetworkGuide(t, eased, yOffset); break;
        case ActiveModal::UninstallSelf:       RenderModalUninstallSelf(t, eased, yOffset); break;
        case ActiveModal::OfflineLaunchPrompt: RenderModalOfflineLaunchPrompt(t, eased, yOffset); break;
        default: break;
    }
}

void LauncherUI::RenderModalCreateLocal(const ThemeConfig& t, float alpha, float yOffset) {
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    constexpr float W = 490.0f;
    const float H = (localLoaderIdx_ == 1) ? 420.0f : 346.0f;
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 1.0f));
    ImGui::Begin("##ModalLocal", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::GetWindowDrawList()->AddRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + W, ImGui::GetWindowPos().y + H),
                                        ToCol32(t.borderAccent), t.childRounding, ImDrawFlags_None, 1.5f);
    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Добавить локальную сборку", "Add Local Instance"));
    ImGui::PopFont();
    ImGui::Separator();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##local_body", ImVec2(-1, H - 122.0f), false);
    ImGui::Spacing();
    ImGui::TextUnformatted(i18n::Tr("Название сборки:", "Instance name:"));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##lname", i18n::Tr("Например, Выживание с друзьями", "e.g. Survival with friends"), localNameBuf_, sizeof(localNameBuf_));
    ImGui::Spacing();
    ImGui::TextUnformatted(i18n::Tr("Версия Minecraft:", "Minecraft version:"));
    ImGui::SetNextItemWidth(-1);
    const char* curMc = (!vanillaVersions_.empty() && selectedVanillaIdx_ < static_cast<int>(vanillaVersions_.size()))
        ? vanillaVersions_[selectedVanillaIdx_].c_str() : "1.21.1";
    if (ImGui::BeginCombo("##lmc", curMc)) {
        for (int i = 0; i < static_cast<int>(vanillaVersions_.size()); ++i) {
            if (ImGui::Selectable(vanillaVersions_[i].c_str(), i == selectedVanillaIdx_)) {
                selectedVanillaIdx_ = i;
                if (localLoaderIdx_ == 1) FetchNeoForgeVersionsAsync(vanillaVersions_[i]);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::Spacing();
    ImGui::TextUnformatted(i18n::Tr("Загрузчик:", "Loader:"));
    ImGui::RadioButton("Vanilla", &localLoaderIdx_, 0);
    ImGui::SameLine(0, 24);
    if (ImGui::RadioButton("NeoForge", &localLoaderIdx_, 1) && !vanillaVersions_.empty()) {
        FetchNeoForgeVersionsAsync(vanillaVersions_[selectedVanillaIdx_]);
    }
    if (localLoaderIdx_ == 1) {
        ImGui::Spacing();
        ImGui::TextUnformatted(i18n::Tr("Версия NeoForge:", "NeoForge version:"));
        ImGui::SetNextItemWidth(-1);
        if (loadingNeoForge_) ImGui::TextColored(t.textSecondary, "%s", i18n::Tr("Загрузка списка...", "Loading versions..."));
        else if (neoforgeVersions_.empty()) ImGui::TextColored(t.statusWarning, i18n::Tr("Не найдены для %s", "None found for %s"), curMc);
        else {
            const char* curNf = neoforgeVersions_[std::min(selectedNeoForgeIdx_, static_cast<int>(neoforgeVersions_.size()) - 1)].c_str();
            if (ImGui::BeginCombo("##lnf", curNf)) {
                for (int i = 0; i < static_cast<int>(neoforgeVersions_.size()); ++i) {
                    if (ImGui::Selectable(neoforgeVersions_[i].c_str(), i == selectedNeoForgeIdx_)) selectedNeoForgeIdx_ = i;
                }
                ImGui::EndCombo();
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Separator();
    ImGui::Spacing();
    ImGui::SetCursorPosX(W - 246.0f);
    if (ImGui::Button(i18n::Tr("Отмена", "Cancel"), ImVec2(106, 36))) activeModal_ = ActiveModal::None;
    ImGui::SameLine(0, 10);
    const bool canCreate = core::Trim(localNameBuf_).size() > 0 && (localLoaderIdx_ == 0 || !neoforgeVersions_.empty());
    ImGui::BeginDisabled(!canCreate);
    if (ImGui::Button(i18n::Tr("Создать", "Create"), ImVec2(106, 36))) {
        config::InstanceConfig inst;
        inst.name = core::Trim(localNameBuf_);
        inst.id = config_.GenerateUniqueInstanceId(inst.name);
        inst.mcVersion = curMc;
        inst.loader = (localLoaderIdx_ == 1) ? config::LoaderType::NeoForge : config::LoaderType::Vanilla;
        if (inst.loader == config::LoaderType::NeoForge && !neoforgeVersions_.empty()) {
            inst.loaderVersion = neoforgeVersions_[selectedNeoForgeIdx_];
        }
        inst.kind = config::InstanceKind::Local;
        std::error_code ec;
        fs::create_directories(config::GetInstanceDir(rootDir_, inst) / "mods", ec);
        config_.instances.push_back(inst);
        SelectInstance(inst.id);
        activeModal_ = ActiveModal::None;
        ShowToast(i18n::Tr("Сборка создана", "Instance created"), inst.name);
    }
    ImGui::EndDisabled();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void LauncherUI::RenderModalEditInstance(const ThemeConfig& t, float alpha, float yOffset) {
    auto* inst = config_.FindInstance(editingInstanceId_);
    if (!inst) { activeModal_ = ActiveModal::None; return; }

    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    constexpr float W = 560.0f;
    constexpr float H = 556.0f;
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 1.0f));
    ImGui::Begin("##ModalEdit", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::GetWindowDrawList()->AddRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + W, ImGui::GetWindowPos().y + H),
                                        ToCol32(t.borderAccent), t.childRounding, ImDrawFlags_None, 1.5f);
    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Настройка сборки", "Edit Instance"));
    ImGui::PopFont();
    ImGui::Separator();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##edit_body", ImVec2(-1, H - 122.0f), false);
    ImGui::Spacing();
    ImGui::TextUnformatted(i18n::Tr("Название сборки:", "Instance name:"));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##ename", editNameBuf_, sizeof(editNameBuf_));
    ImGui::Spacing();
    ImGui::TextUnformatted(i18n::Tr("Версия Minecraft:", "Minecraft version:"));
    ImGui::SetNextItemWidth(180);
    ImGui::InputTextWithHint("##emc", "1.21.1", editMcVerBuf_, sizeof(editMcVerBuf_));
    ImGui::Spacing();
    ImGui::TextUnformatted(i18n::Tr("Загрузчик:", "Loader:"));
    ImGui::RadioButton("Vanilla##el0", &editLoaderIdx_, 0);
    ImGui::SameLine(0, 18);
    ImGui::RadioButton("NeoForge##el1", &editLoaderIdx_, 1);
    ImGui::SameLine(0, 18);
    ImGui::RadioButton("Forge##el2", &editLoaderIdx_, 2);

    if (editLoaderIdx_ != 0) {
        ImGui::TextUnformatted(i18n::Tr("Версия загрузчика:", "Loader version:"));
        ImGui::SetNextItemWidth(240);
        ImGui::InputTextWithHint("##elv", "21.1.241", editLoaderVerBuf_, sizeof(editLoaderVerBuf_));
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextUnformatted(i18n::Tr("Свой лимит памяти (МБ, пусто = общий):", "Custom RAM limit (MB, empty = global):"));
    ImGui::SetNextItemWidth(160);
    ImGui::InputTextWithHint("##eram", i18n::Tr("Например, 6144", "e.g. 6144"), editRamBuf_, sizeof(editRamBuf_), ImGuiInputTextFlags_CharsDecimal);
    {
        static constexpr std::array<int, 5> kPresets = {4096, 6144, 8192, 12288, 16384};
        if (ImGui::Button(i18n::Tr("Общий", "Default"), ImVec2(68, 26))) editRamBuf_[0] = '\0';
        for (int mb : kPresets) {
            if (mb > systemRamMb_) continue;
            ImGui::SameLine(0, 6);
            char pl[20];
            std::snprintf(pl, sizeof(pl), i18n::IsEn() ? "%d GB##er" : "%d ГБ##er", mb / 1024);
            if (ImGui::Button(pl, ImVec2(56, 26))) {
                CopyToBuf(editRamBuf_, sizeof(editRamBuf_), std::to_string(mb));
            }
        }
    }
    ImGui::TextUnformatted(i18n::Tr("Свой путь к Java (пусто = общий):", "Custom Java path (empty = global):"));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##ejava", "C:\\Program Files\\Java\\jdk-21\\bin\\java.exe", editJavaBuf_, sizeof(editJavaBuf_));
    ImGui::TextUnformatted(i18n::Tr("Свои аргументы JVM:", "Custom JVM arguments:"));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##ejvm", "-XX:+UseG1GC", editJvmBuf_, sizeof(editJvmBuf_));
    if (ImGui::Button(i18n::Tr("Импорт аргументов...##eimp_jvm", "Import args...##eimp_jvm"), ImVec2(178, 28))) {
        ImGui::OpenPopup("##imp_jvm_popup");
    }
    ImGui::SameLine(0, 8);
    if (ImGui::Button(i18n::Tr("Экспорт аргументов...##eexp_jvm", "Export args...##eexp_jvm"), ImVec2(178, 28))) {
        ImGui::OpenPopup("##exp_jvm_popup");
    }

    if (ImGui::BeginPopup("##imp_jvm_popup")) {
        bool anySource = false;
        if (!core::Trim(config_.defaultJvmArgs).empty()) {
            anySource = true;
            if (ImGui::MenuItem(i18n::Tr("Общие настройки Apex Native MC", "Apex Native MC global defaults"))) {
                CopyToBuf(editJvmBuf_, sizeof(editJvmBuf_), config_.defaultJvmArgs);
            }
        }
        for (const auto& other : config_.instances) {
            if (other.id == inst->id || core::Trim(other.customJvmArgs).empty()) continue;
            anySource = true;
            if (ImGui::MenuItem((std::string(i18n::Tr("Сборка: ", "Instance: ")) + other.name).c_str())) {
                CopyToBuf(editJvmBuf_, sizeof(editJvmBuf_), other.customJvmArgs);
                if (other.ramMb > 0) CopyToBuf(editRamBuf_, sizeof(editRamBuf_), std::to_string(other.ramMb));
            }
        }
        if (!externalJvmPresets_.empty()) {
            if (anySource) ImGui::Separator();
            for (const auto& preset : externalJvmPresets_) {
                anySource = true;
                std::string label = preset.sourceLabel;
                if (preset.ramMb > 0) {
                    label += " (" + std::to_string(preset.ramMb) + i18n::Tr(" МБ)", " MB)");
                }
                if (ImGui::MenuItem(label.c_str())) {
                    if (!preset.jvmArgs.empty()) CopyToBuf(editJvmBuf_, sizeof(editJvmBuf_), preset.jvmArgs);
                    if (preset.ramMb > 0) CopyToBuf(editRamBuf_, sizeof(editRamBuf_), std::to_string(preset.ramMb));
                    ShowToast(i18n::Tr("Аргументы подставлены", "JVM args applied"), std::string(i18n::Tr("Источник: ", "Source: ")) + preset.sourceLabel);
                }
            }
        }
        if (!anySource) {
            ImGui::MenuItem(i18n::Tr("Сохранённых аргументов не найдено", "No saved presets found"), nullptr, false, false);
        }
        ImGui::EndPopup();
    }

    if (ImGui::BeginPopup("##exp_jvm_popup")) {
        const std::string curArgs = core::Trim(editJvmBuf_);
        if (curArgs.empty()) {
            ImGui::MenuItem(i18n::Tr("Поле аргументов пусто", "Arguments field is empty"), nullptr, false, false);
        } else {
            if (ImGui::MenuItem(i18n::Tr("В общие настройки лаунчера", "To global launcher defaults"))) {
                config_.defaultJvmArgs = curArgs;
                CopyToBuf(jvmArgsBuf_, sizeof(jvmArgsBuf_), curArgs);
                SaveConfig();
                ShowToast(i18n::Tr("Аргументы применены", "JVM args applied"), i18n::Tr("Сохранены как общие по умолчанию.", "Saved as global defaults."));
            }
            if (ImGui::MenuItem(i18n::Tr("Во все сборки", "To all instances"))) {
                for (auto& other : config_.instances) {
                    other.customJvmArgs = curArgs;
                }
                SaveConfig();
                ShowToast(i18n::Tr("Аргументы применены", "JVM args applied"), i18n::Tr("Скопированы во все сборки.", "Copied to all instances."));
            }
            if (config_.instances.size() > 1) {
                ImGui::Separator();
                for (auto& other : config_.instances) {
                    if (other.id == inst->id) continue;
                    if (ImGui::MenuItem((std::string(i18n::Tr("В сборку: ", "To instance: ")) + other.name).c_str())) {
                        other.customJvmArgs = curArgs;
                        SaveConfig();
                        ShowToast(i18n::Tr("Аргументы применены", "JVM args applied"), std::string(i18n::Tr("Скопированы в «", "Copied to \"")) + other.name + i18n::Tr("».", "\"."));
                    }
                }
            }
        }
        ImGui::EndPopup();
    }

    if (inst->kind == config::InstanceKind::Network) {
        ImGui::Spacing();
        ImGui::TextUnformatted(i18n::Tr("Адрес manifest.json:", "manifest.json URL:"));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##eurl", "http://100.64.0.10:8080/pack/manifest.json", editUrlBuf_, sizeof(editUrlBuf_));
        ImGui::TextUnformatted(i18n::Tr("Токен доступа:", "Access token:"));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##etok", i18n::Tr("Необязательно", "Optional"), editTokenBuf_, sizeof(editTokenBuf_), ImGuiInputTextFlags_Password);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Separator();
    ImGui::Spacing();
    ImGui::SetCursorPosX(W - 252.0f);
    if (ImGui::Button(i18n::Tr("Отмена", "Cancel"), ImVec2(106, 36))) activeModal_ = ActiveModal::None;
    ImGui::SameLine(0, 10);
    if (ImGui::Button(i18n::Tr("Сохранить", "Save"), ImVec2(114, 36))) {
        const std::string newName = core::Trim(editNameBuf_);
        if (!newName.empty()) inst->name = newName;
        const std::string newMc = core::Trim(editMcVerBuf_);
        if (!newMc.empty()) inst->mcVersion = newMc;
        inst->loader = (editLoaderIdx_ == 1) ? config::LoaderType::NeoForge
                     : (editLoaderIdx_ == 2) ? config::LoaderType::Forge
                     : config::LoaderType::Vanilla;
        inst->loaderVersion = (inst->loader == config::LoaderType::Vanilla) ? "" : core::Trim(editLoaderVerBuf_);
        const std::string ramStr = core::Trim(editRamBuf_);
        inst->ramMb = ramStr.empty() ? 0 : std::max(0, std::atoi(ramStr.c_str()));
        inst->customJavaPath = core::Trim(editJavaBuf_);
        inst->customJvmArgs = core::Trim(editJvmBuf_);
        if (inst->kind == config::InstanceKind::Network) {
            inst->manifestUrl = core::Trim(editUrlBuf_);
            inst->authToken = core::Trim(editTokenBuf_);
        }
        SaveConfig();
        RefreshSelectedInstanceData();
        activeModal_ = ActiveModal::None;
        ShowToast(i18n::Tr("Сборка обновлена", "Instance updated"), i18n::Tr("Изменения сохранены.", "Changes saved."));
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void LauncherUI::RenderModalAddNetwork(const ThemeConfig& t, float alpha, float yOffset) {
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    constexpr float W = 580.0f;
    constexpr float H = 500.0f;
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 1.0f));
    ImGui::Begin("##ModalNet", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    dl->AddRect(wp, ImVec2(wp.x + W, wp.y + H), ToCol32(t.borderAccent), t.childRounding, ImDrawFlags_None, 1.5f);
    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Добавить сетевую сборку", "Add Network Modpack"));
    ImGui::PopFont();
    ImGui::Separator();

    // Easy / Advanced segmented switcher
    {
        ImGui::Spacing();
        const ImVec2 segPos = ImGui::GetCursorScreenPos();
        const float segW = W - 48.0f;
        const float halfW = (segW - 8.0f) * 0.5f;
        dl->AddRectFilled(segPos, ImVec2(segPos.x + segW, segPos.y + 34.0f), ToCol32(t.frameBg, 0.55f), 8.0f);
        if (DrawSegmentedTab(dl, fontRegular_, "##net_tab_easy",
                             i18n::Tr("Простой (IP или ссылка)", "Easy (IP or URL)"),
                             ImVec2(segPos.x + 2, segPos.y + 2),
                             ImVec2(segPos.x + halfW + 2, segPos.y + 32.0f),
                             netUiMode_ == 0, t)) {
            netUiMode_ = 0;
            netPreviewError_.clear();
        }
        if (DrawSegmentedTab(dl, fontRegular_, "##net_tab_adv",
                             i18n::Tr("Расширенный (URL манифеста)", "Advanced (Manifest URL)"),
                             ImVec2(segPos.x + halfW + 6, segPos.y + 2),
                             ImVec2(segPos.x + segW - 2, segPos.y + 32.0f),
                             netUiMode_ == 1, t)) {
            netUiMode_ = 1;
            netPreviewError_.clear();
        }
        ImGui::SetCursorScreenPos(ImVec2(segPos.x, segPos.y + 42.0f));
    }

    const std::string effectiveRaw = (netUiMode_ == 0) ? core::Trim(easyNetInputBuf_) : core::Trim(netUrlBuf_);
    const std::string effectiveUrl = (netUiMode_ == 0) ? sync::NormalizeManifestUrl(effectiveRaw) : effectiveRaw;

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##net_body", ImVec2(-1, H - 172.0f), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::Spacing();

    if (netUiMode_ == 0) {
        ImGui::TextUnformatted(i18n::Tr("IP друга, IP:порт или готовая ссылка:", "Friend's IP, IP:port, or full URL:"));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##enurl", "100.121.112.61", easyNetInputBuf_, sizeof(easyNetInputBuf_));
        if (!effectiveRaw.empty()) {
            ImGui::PushFont(fontSmall_);
            ImGui::TextColored(t.textMuted, "%s %s", i18n::Tr("Подключение к:", "Will connect to:"), effectiveUrl.c_str());
            ImGui::PopFont();
        }
        ImGui::Spacing();
        ImGui::TextUnformatted(i18n::Tr("Пароль (если друг задал):", "Password (if friend set one):"));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##entok", i18n::Tr("Оставьте пустым, если без пароля", "Leave empty if no password"), netTokenBuf_, sizeof(netTokenBuf_), ImGuiInputTextFlags_Password);
        ImGui::Spacing();

        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(t.accentPrimary.x, t.accentPrimary.y, t.accentPrimary.z, 0.08f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 10));
        ImGui::BeginChild("##net_easy_hint", ImVec2(-1, 0),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PushFont(fontSmall_);
        ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Никаких команд и путей:", "No commands or paths needed:"));
        ImGui::TextWrapped("%s", i18n::Tr(
            "Просто вставьте IP друга (например, 100.121.112.61 из Tailscale или 192.168.1.5 из LAN). Лаунчер сам добавит http://, порт :8080 и /pack/manifest.json.",
            "Just paste your friend's IP (e.g. 100.121.112.61 from Tailscale or 192.168.1.5 on LAN). The launcher automatically adds http://, :8080, and /pack/manifest.json."));
        ImGui::PopFont();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    } else {
        ImGui::TextUnformatted(i18n::Tr("Адрес manifest.json:", "manifest.json URL:"));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##nurl", "http://100.64.0.10:8080/pack/manifest.json", netUrlBuf_, sizeof(netUrlBuf_));
        ImGui::Spacing();
        ImGui::TextUnformatted(i18n::Tr("Пароль или токен доступа:", "Password or access token:"));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##ntok", i18n::Tr("Оставьте пустым, если сервер без пароля", "Leave empty if server has no token"), netTokenBuf_, sizeof(netTokenBuf_), ImGuiInputTextFlags_Password);
        ImGui::Spacing();

        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(t.accentPrimary.x, t.accentPrimary.y, t.accentPrimary.z, 0.08f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 10));
        ImGui::BeginChild("##net_guide", ImVec2(-1, 0),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PushFont(fontSmall_);
        ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Как подключиться к сборке друга:", "How to join a friend's pack:"));
        ImGui::TextWrapped("%s", i18n::Tr(
            "1. Подключитесь к общей сети Tailscale или локальной сети.\n2. Вставьте ссылку вида http://100.x.y.z:8080/pack/manifest.json и нажмите «Проверить адрес».",
            "1. Join the same Tailscale or LAN network.\n2. Paste the http://100.x.y.z:8080/pack/manifest.json URL and click \"Verify URL\"."));
        ImGui::PopFont();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }
    ImGui::Spacing();

    ImGui::BeginDisabled(netChecking_ || effectiveUrl.empty());
    if (ImGui::Button(netChecking_ ? i18n::Tr("Проверка...", "Checking...") : i18n::Tr("Проверить адрес", "Verify URL"), ImVec2(190, 34))) {
        netChecking_ = true;
        netPreviewError_.clear();
        previewManifest_.reset();
        const std::string url = effectiveUrl;
        const std::string tok = core::Trim(netTokenBuf_);
        RunBgThread([this, url, tok](std::stop_token st) {
            auto fetched = sync::FetchManifest(url, tok, st);
            if (st.stop_requested()) return;
            tasks_.PostUiEvent([this, fetched = std::move(fetched)]() {
                netChecking_ = false;
                if (fetched.ok) previewManifest_ = fetched.manifest;
                else netPreviewError_ = fetched.error;
            });
        });
    }
    ImGui::EndDisabled();
    ImGui::Spacing();
    if (!netPreviewError_.empty()) ImGui::TextColored(t.statusError, "%s", netPreviewError_.c_str());
    else if (previewManifest_.has_value()) {
        const auto& m = *previewManifest_;
        ImGui::TextColored(t.statusReady, i18n::Tr("Найдена: %s (v%s)", "Found: %s (v%s)"), m.name.c_str(), m.version.c_str());
        ImGui::TextColored(t.textSecondary, i18n::Tr("Версия: %s %s  •  Файлов: %zu", "Version: %s %s  •  Files: %zu"),
                           config::LoaderTypeToString(m.loader).c_str(), m.mcVersion.c_str(), m.files.size());
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Separator();
    ImGui::Spacing();
    if (ImGui::Button(i18n::Tr("Подробный гайд...", "Full guide..."), ImVec2(154, 36))) {
        activeModal_ = ActiveModal::NetworkGuide;
    }
    ImGui::SameLine(W - 266.0f);
    if (ImGui::Button(i18n::Tr("Отмена", "Cancel"), ImVec2(106, 36))) activeModal_ = ActiveModal::None;
    ImGui::SameLine(0, 10);
    ImGui::BeginDisabled(!previewManifest_.has_value());
    if (ImGui::Button(i18n::Tr("Добавить", "Add"), ImVec2(128, 36))) {
        const auto& m = *previewManifest_;
        config::InstanceConfig inst;
        inst.name = m.name;
        inst.id = config_.GenerateUniqueInstanceId(inst.name);
        inst.mcVersion = m.mcVersion;
        inst.loader = m.loader;
        inst.loaderVersion = m.loaderVersion;
        inst.kind = config::InstanceKind::Network;
        inst.manifestUrl = effectiveUrl;
        inst.authToken = core::Trim(netTokenBuf_);
        inst.packVersion = m.version;
        std::error_code ec;
        fs::create_directories(config::GetInstanceDir(rootDir_, inst), ec);
        config_.instances.push_back(inst);
        SelectInstance(inst.id);
        syncStatuses_[inst.id] = config::SyncStatus::Outdated;
        activeModal_ = ActiveModal::None;
        ShowToast(i18n::Tr("Сетевая сборка добавлена", "Network pack added"), i18n::Tr("Нажмите «Играть», чтобы скачать файлы.", "Click Play to download files."));
    }
    ImGui::EndDisabled();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void LauncherUI::RenderModalImportPack(const ThemeConfig& t, float alpha, float yOffset) {
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    constexpr float W = 640.0f;
    constexpr float H = 500.0f;
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 1.0f));
    ImGui::Begin("##ModalImport", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::GetWindowDrawList()->AddRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + W, ImGui::GetWindowPos().y + H),
                                        ToCol32(t.borderAccent), t.childRounding, ImDrawFlags_None, 1.5f);
    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Импорт сборки (TLauncher / Prism Launcher)", "Import Modpack (TLauncher / Prism Launcher)"));
    ImGui::PopFont();
    ImGui::Separator();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##imp_body", ImVec2(-1, H - 122.0f), false);
    ImGui::Spacing();
    if (ImGui::Button(i18n::Tr("Выбрать папку вручную...", "Browse folder..."), ImVec2(226, 34))) {
        const std::string chosen = BrowseForFolder(i18n::Tr("Выберите папку сборки", "Select modpack folder"));
        if (!chosen.empty()) {
            if (auto pack = importer::InspectExternalFolder(core::Utf8ToPath(chosen))) {
                detectedExternal_.push_back(*pack);
                selectedExternalIdx_ = static_cast<int>(detectedExternal_.size()) - 1;
            } else {
                ShowToast(i18n::Tr("Папка не распознана", "Folder not recognized"), i18n::Tr("В выбранной папке не найдены моды, конфиги или миры.", "No mods, configs, or worlds found in this folder."), true);
            }
        }
    }
    ImGui::SameLine(0, 12);
    if (ImGui::Button(scanningExternal_ ? i18n::Tr("Поиск...", "Scanning...") : i18n::Tr("Найти заново", "Rescan"), ImVec2(142, 34)) && !scanningExternal_) {
        ScanExternalPacksAsync();
    }
    ImGui::Spacing();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(t.windowBg.x, t.windowBg.y, t.windowBg.z, 0.45f));
    ImGui::BeginChild("##ext_list", ImVec2(-1, 260), true);
    if (scanningExternal_) {
        ImGui::TextColored(t.textSecondary, "%s", i18n::Tr("Сканирование TLauncher и Prism Launcher...", "Scanning TLauncher and Prism Launcher..."));
    } else if (detectedExternal_.empty()) {
        ImGui::TextColored(t.textMuted, "%s", i18n::Tr("Сборки не найдены автоматически — выберите папку вручную.", "No modpacks found automatically — pick a folder manually."));
    } else {
        for (int i = 0; i < static_cast<int>(detectedExternal_.size()); ++i) {
            const auto& ext = detectedExternal_[i];
            const bool isSel = (i == selectedExternalIdx_);
            const float cw = ImGui::GetContentRegionAvail().x;
            const ImVec2 cMin = ImGui::GetCursorScreenPos();
            const ImVec2 cMax(cMin.x + cw, cMin.y + 66.0f);

            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##ext_card", ImVec2(cw, 66.0f))) selectedExternalIdx_ = i;
            const bool hov = ImGui::IsItemHovered();
            ImGui::PopID();

            ImDrawList* idl = ImGui::GetWindowDrawList();
            idl->AddRectFilled(cMin, cMax,
                               ToCol32(isSel ? t.accentPrimary : (hov ? t.cardHoverBg : t.cardBg), isSel ? 0.16f : 0.92f),
                               t.frameRounding);
            idl->AddRect(cMin, cMax,
                         ToCol32(isSel ? t.accentPrimary : (hov ? t.borderAccent : t.border)),
                         t.frameRounding, ImDrawFlags_None, isSel ? 1.6f : 1.0f);

            // Launcher badge chip
            const ImVec2 bMin(cMin.x + 12, cMin.y + 10);
            const ImVec2 bSz = fontSmall_->CalcTextSizeA(fontSmall_->FontSize, 160, 0, ext.sourceLauncher.c_str());
            idl->AddRectFilled(bMin, ImVec2(bMin.x + bSz.x + 14, bMin.y + 20),
                               ToCol32(t.accentPrimary, 0.20f), 10.0f);
            idl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(bMin.x + 7, bMin.y + 2),
                         ToCol32(t.textAccent), ext.sourceLauncher.c_str());

            const std::string title = core::TruncateUtf8(ext.name, 40);
            idl->AddText(fontBold_, fontBold_->FontSize, ImVec2(bMin.x + bSz.x + 24, cMin.y + 10),
                         ToCol32(t.textPrimary), title.c_str());

            std::string ldr = (ext.loader == config::LoaderType::NeoForge) ? "NeoForge"
                            : (ext.loader == config::LoaderType::Forge) ? "Forge" : "Vanilla";
            const std::string meta = ldr + " " + ext.mcVersion +
                                     (ext.loaderVersion.empty() ? "" : (" (" + ext.loaderVersion + ")")) +
                                     i18n::Tr("  •  Модов: ", "  •  Mods: ") + std::to_string(ext.modCount);
            idl->AddText(fontSmall_, fontSmall_->FontSize, ImVec2(cMin.x + 12, cMin.y + 39),
                         ToCol32(t.textSecondary), meta.c_str());
            ImGui::Spacing();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::Spacing();
    ImGui::Checkbox(i18n::Tr("Скопировать настройки игрока (options.txt, серверы, шейдеры, метки)", "Copy player settings (options.txt, servers, shaders, waypoints)"), &importIncludeUserSettings_);
    ImGui::Checkbox(i18n::Tr("Скопировать также миры (saves/)", "Also copy worlds (saves/)"), &importIncludeSaves_);
    ImGui::Checkbox(i18n::Tr("Перенести JVM-аргументы и лимит ОЗУ (если найдены)", "Import JVM arguments and RAM limit (if found)"), &importIncludeJvmArgs_);
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Separator();
    ImGui::Spacing();
    ImGui::SetCursorPosX(W - 266.0f);
    if (ImGui::Button(i18n::Tr("Отмена", "Cancel"), ImVec2(106, 36))) activeModal_ = ActiveModal::None;
    ImGui::SameLine(0, 10);
    const bool canImport = (selectedExternalIdx_ >= 0 && selectedExternalIdx_ < static_cast<int>(detectedExternal_.size()) && !tasks_.IsBusy());
    ImGui::BeginDisabled(!canImport);
    if (ImGui::Button(i18n::Tr("Импортировать", "Import"), ImVec2(132, 36))) {
        const auto pack = detectedExternal_[selectedExternalIdx_];
        config::InstanceConfig inst;
        inst.name = pack.name;
        inst.id = config_.GenerateUniqueInstanceId(inst.name);
        inst.mcVersion = pack.mcVersion;
        inst.loader = pack.loader;
        inst.loaderVersion = pack.loaderVersion;
        inst.kind = config::InstanceKind::Local;
        if (importIncludeJvmArgs_) {
            if (!pack.jvmArgs.empty() && importer::HasRiskyJvmArgs(pack.jvmArgs)) {
                ShowToast(i18n::Tr("Пропущены тяжёлые JVM-флаги", "Skipped risky JVM flags"),
                          i18n::Tr("Обнаружены ZGC/AlwaysPreTouch из другого лаунчера — они могут вызывать лаги. Использован безопасный G1GC.",
                                   "Detected ZGC/AlwaysPreTouch flags from another launcher which can hurt FPS. Using safe G1GC instead."),
                          true);
            } else if (!pack.jvmArgs.empty()) {
                inst.customJvmArgs = pack.jvmArgs;
            }
            if (pack.ramMb >= 1024) inst.ramMb = std::min(pack.ramMb, systemRamMb_);
        }
        const fs::path destDir = config::GetInstanceDir(rootDir_, inst);
        const bool copySaves = importIncludeSaves_;
        const bool copyUserSettings = importIncludeUserSettings_;
        tasks_.StartTask(std::string(i18n::Tr("Импорт ", "Importing ")) + pack.name, [this, pack, inst, destDir, copySaves, copyUserSettings](core::TaskManager& tm, std::stop_token st) {
            const auto res = importer::ImportExternalPack(pack, destDir, copySaves, copyUserSettings, [&](float pr, const std::string& txt) {
                tm.SetProgress(pr, txt);
            }, st);
            tm.PostUiEvent([this, res, inst]() {
                if (res.ok) {
                    config_.instances.push_back(inst);
                    SelectInstance(inst.id);
                    ShowToast(i18n::Tr("Импорт завершён", "Import complete"), std::string(i18n::Tr("Скопировано файлов: ", "Files copied: ")) + std::to_string(res.filesCopied));
                } else {
                    ShowToast(i18n::Tr("Ошибка импорта", "Import failed"), res.error, true);
                }
            });
        });
        activeModal_ = ActiveModal::None;
    }
    ImGui::EndDisabled();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void LauncherUI::RenderModalExportPack(const ThemeConfig& t, float alpha, float yOffset) {
    auto* inst = GetSelectedInstance();
    if (!inst) { activeModal_ = ActiveModal::None; return; }

    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    constexpr float W = 640.0f;
    constexpr float H = 550.0f;
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 1.0f));
    ImGui::Begin("##ModalExport", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wp = ImGui::GetWindowPos();
    dl->AddRect(wp, ImVec2(wp.x + W, wp.y + H), ToCol32(t.borderAccent), t.childRounding, ImDrawFlags_None, 1.5f);
    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.textAccent, i18n::Tr("Выложить сборку: %s", "Export pack: %s"), inst->name.c_str());
    ImGui::PopFont();
    ImGui::Separator();

    // Easy / Advanced segmented switcher
    {
        ImGui::Spacing();
        const ImVec2 segPos = ImGui::GetCursorScreenPos();
        const float segW = W - 48.0f;
        const float halfW = (segW - 8.0f) * 0.5f;
        dl->AddRectFilled(segPos, ImVec2(segPos.x + segW, segPos.y + 34.0f), ToCol32(t.frameBg, 0.55f), 8.0f);
        if (DrawSegmentedTab(dl, fontRegular_, "##exp_tab_easy",
                             i18n::Tr("Простой (раздать другу)", "Easy (Share to friend)"),
                             ImVec2(segPos.x + 2, segPos.y + 2),
                             ImVec2(segPos.x + halfW + 2, segPos.y + 32.0f),
                             exportUiMode_ == 0, t)) {
            exportUiMode_ = 0;
            RefreshDetectedAdapters();
        }
        if (DrawSegmentedTab(dl, fontRegular_, "##exp_tab_adv",
                             i18n::Tr("Расширенный (экспорт)", "Advanced (Manual export)"),
                             ImVec2(segPos.x + halfW + 6, segPos.y + 2),
                             ImVec2(segPos.x + segW - 2, segPos.y + 32.0f),
                             exportUiMode_ == 1, t)) {
            exportUiMode_ = 1;
        }
        ImGui::SetCursorScreenPos(ImVec2(segPos.x, segPos.y + 42.0f));
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##exp_body", ImVec2(-1, H - 172.0f), false);
    ImGui::Spacing();

    if (exportUiMode_ == 0) {
        const bool isServing = shareServer_.IsRunning();
        const auto sStats = shareServer_.GetStats();

        ImGui::TextUnformatted(i18n::Tr("Сеть для раздачи (определяется автоматически):", "Network adapter (auto-detected):"));
        const float comboW = W - 172.0f;
        ImGui::SetNextItemWidth(comboW);
        const std::string curAdapterLabel =
            (selectedAdapterIdx_ >= 0 && selectedAdapterIdx_ < static_cast<int>(detectedAdapters_.size()))
                ? detectedAdapters_[selectedAdapterIdx_].label
                : i18n::Tr("Нет активных сетей", "No active adapters");
        if (ImGui::BeginCombo("##easy_adapter", curAdapterLabel.c_str())) {
            for (int i = 0; i < static_cast<int>(detectedAdapters_.size()); ++i) {
                const auto& ad = detectedAdapters_[i];
                if (ImGui::Selectable(ad.label.c_str(), i == selectedAdapterIdx_)) {
                    selectedAdapterIdx_ = i;
                    CopyToBuf(easyShareIpBuf_, sizeof(easyShareIpBuf_), ad.ip);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0, 8);
        if (ImGui::Button(i18n::Tr("Обновить", "Refresh"), ImVec2(106, 0))) {
            RefreshDetectedAdapters();
        }
        ImGui::Spacing();

        ImGui::TextUnformatted(i18n::Tr("IP-адрес:", "IP address:"));
        ImGui::SameLine(270.0f);
        ImGui::TextUnformatted(i18n::Tr("Порт:", "Port:"));
        ImGui::SetNextItemWidth(250.0f);
        ImGui::InputTextWithHint("##es_ip", "100.121.112.61", easyShareIpBuf_, sizeof(easyShareIpBuf_));
        ImGui::SameLine(270.0f);
        ImGui::SetNextItemWidth(110.0f);
        ImGui::InputInt("##es_port", &easySharePort_, 0, 0);
        easySharePort_ = std::clamp(easySharePort_, 1, 65535);
        ImGui::Spacing();

        ImGui::TextUnformatted(i18n::Tr("Пароль (необязательно):", "Password (optional):"));
        ImGui::SameLine(270.0f);
        ImGui::TextUnformatted(i18n::Tr("Версия пакета:", "Pack version:"));
        ImGui::SetNextItemWidth(250.0f);
        ImGui::InputTextWithHint("##es_tok", i18n::Tr("Пусто = без пароля", "Empty = no password"),
                                 easyShareTokenBuf_, sizeof(easyShareTokenBuf_), ImGuiInputTextFlags_Password);
        ImGui::SameLine(270.0f);
        ImGui::SetNextItemWidth(110.0f);
        ImGui::InputTextWithHint("##es_ver", "1.0.0", exportPackVerBuf_, sizeof(exportPackVerBuf_));
        ImGui::SameLine(0, 6);
        if (ImGui::Button("+0.0.1##es_bump", ImVec2(66, 0))) {
            std::string v = core::Trim(exportPackVerBuf_);
            if (v.empty()) {
                v = "1.0.1";
            } else {
                const size_t dot = v.rfind('.');
                if (dot != std::string::npos && dot + 1 < v.size()) {
                    const std::string tail = v.substr(dot + 1);
                    bool allDigits = true;
                    for (unsigned char ch : tail) {
                        if (!std::isdigit(ch)) { allDigits = false; break; }
                    }
                    if (allDigits) {
                        const int next = std::atoi(tail.c_str()) + 1;
                        v = v.substr(0, dot + 1) + std::to_string(next);
                    } else {
                        v += ".1";
                    }
                } else {
                    v += ".1";
                }
            }
            CopyToBuf(exportPackVerBuf_, sizeof(exportPackVerBuf_), v);
        }
        ImGui::Spacing();

        const std::string shareIp = core::Trim(easyShareIpBuf_).empty() ? "127.0.0.1" : core::Trim(easyShareIpBuf_);
        const int sharePort = isServing ? sStats.port : easySharePort_;
        const std::string baseUrlPreview = "http://" + shareIp + ":" + std::to_string(sharePort) + "/pack/";
        const std::string manifestUrlPreview = baseUrlPreview + "manifest.json";

        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(t.accentPrimary.x, t.accentPrimary.y, t.accentPrimary.z, 0.08f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 10));
        ImGui::BeginChild("##es_url_box", ImVec2(-1, 0),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PushFont(fontSmall_);
        ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Ссылка для друга:", "Link for your friend:"));
        ImGui::TextColored(t.textPrimary, "%s", manifestUrlPreview.c_str());
        ImGui::TextColored(t.textMuted, "%s", i18n::Tr(
            "Zero-copy: файлы раздаются напрямую из сборки без дублирования на диске (только manifest.json ~200 КБ).",
            "Zero-copy: serves files directly from your instance without duplicating gigabytes (only manifest.json ~200 KB)."));
        ImGui::PopFont();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::Spacing();

        if (isServing) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(t.statusReady.x, t.statusReady.y, t.statusReady.z, 0.14f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 10));
            ImGui::BeginChild("##es_live", ImVec2(-1, 0),
                              ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            ImGui::TextColored(t.statusReady, i18n::Tr("Раздача активна на порту %d", "Sharing active on port %d"), sStats.port);
            ImGui::PushFont(fontSmall_);
            ImGui::TextColored(t.textSecondary,
                               i18n::Tr("Запросов: %llu  •  Отдано: %s  •  Подключений: %zu",
                                        "Requests: %llu  •  Sent: %s  •  Active: %zu"),
                               static_cast<unsigned long long>(sStats.requestsServed),
                               core::FormatBytes(sStats.bytesSent).c_str(),
                               sStats.activeClients);
            ImGui::PopFont();
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            ImGui::Spacing();
        }

        if (ImGui::Button(i18n::Tr("Скопировать ссылку", "Copy link"), ImVec2(175, 32))) {
            CopyTextToClipboard(manifestUrlPreview);
            ShowToast(i18n::Tr("Скопировано", "Copied"), manifestUrlPreview);
        }
        ImGui::SameLine(0, 8);
        if (ImGui::Button(i18n::Tr("Открыть порт в Брандмауэре", "Open Firewall Port"), ImVec2(235, 32))) {
            if (net::OpenFirewallPortElevated(sharePort)) {
                ShowToast(i18n::Tr("Брандмауэр Windows", "Windows Firewall"),
                          i18n::Tr("Правило добавлено для TCP порта.", "Firewall rule requested for TCP port."));
            } else {
                ShowToast(i18n::Tr("Брандмауэр Windows", "Windows Firewall"),
                          i18n::Tr("Запрос отменён или не удалось запустить netsh.", "Elevation canceled or failed to run netsh."), true);
            }
        }
        if (isServing) {
            ImGui::SameLine(0, 8);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(t.statusError.x, t.statusError.y, t.statusError.z, 0.20f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(t.statusError.x, t.statusError.y, t.statusError.z, 0.36f));
            ImGui::PushStyleColor(ImGuiCol_Text, t.statusError);
            if (ImGui::Button(i18n::Tr("Остановить", "Stop"), ImVec2(118, 32))) {
                shareServer_.Stop();
                ShowToast(i18n::Tr("Раздача остановлена", "Sharing stopped"));
            }
            ImGui::PopStyleColor(3);
        }
    } else {
        ImGui::RadioButton(i18n::Tr("Для игроков (manifest.json)", "Players (manifest.json)"), &exportMode_, 0);
        ImGui::SameLine(0, 24);
        ImGui::RadioButton(i18n::Tr("Для Linux-сервера (start.sh)", "Linux server (start.sh)"), &exportMode_, 1);
        ImGui::Spacing();
        ImGui::TextUnformatted(i18n::Tr("Папка для сохранения:", "Output folder:"));
        ImGui::SetNextItemWidth(W - 160);
        ImGui::InputTextWithHint("##eout", i18n::Tr("Выберите папку через «Обзор...»", "Pick a folder via Browse..."), exportOutDirBuf_, sizeof(exportOutDirBuf_));
        ImGui::SameLine(0, 10);
        if (ImGui::Button(i18n::Tr("Обзор...", "Browse..."), ImVec2(96, 0))) {
            const std::string chosen = BrowseForFolder(i18n::Tr("Выберите папку экспорта", "Select export folder"));
            if (!chosen.empty()) CopyToBuf(exportOutDirBuf_, sizeof(exportOutDirBuf_), chosen);
        }
        ImGui::Spacing();

        if (exportMode_ == 0) {
            ImGui::TextUnformatted(i18n::Tr("Базовый адрес / хост (пропишется в manifest.json):", "Base URL / host (written into manifest.json):"));
            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint("##ebase", "http://100.64.0.10:8080/pack/", exportBaseUrlBuf_, sizeof(exportBaseUrlBuf_));
            if (UrlHostLooksPrivateWithoutPort(exportBaseUrlBuf_)) {
                ImGui::PushFont(fontSmall_);
                ImGui::TextColored(t.statusWarning, "%s", i18n::Tr(
                    "Похоже, не указан порт (например, :8080). Без порта друг получит ошибку тайм-аута 12002!",
                    "Port appears to be missing (e.g. :8080). Without a port your friend may get timeout error 12002!"));
                ImGui::PopFont();
            }
            ImGui::Spacing();
            ImGui::TextUnformatted(i18n::Tr("Версия пакета:", "Pack version:"));
            ImGui::SetNextItemWidth(160);
            ImGui::InputTextWithHint("##ever", "1.0.0", exportPackVerBuf_, sizeof(exportPackVerBuf_));
            ImGui::Spacing();
            ImGui::Checkbox("mods/", &exportDirMods_);
            ImGui::SameLine(0, 20);
            ImGui::Checkbox("config/", &exportDirConfig_);
            ImGui::SameLine(0, 20);
            ImGui::Checkbox("resourcepacks/", &exportDirResourcePacks_);
        } else {
            ImGui::SetNextItemWidth(120);
            ImGui::SliderInt(i18n::Tr("Мин ГБ##smin", "Min GB##smin"), &exportServerMinRamGb_, 1, 32);
            ImGui::SameLine(0, 20);
            ImGui::SetNextItemWidth(120);
            ImGui::SliderInt(i18n::Tr("Макс ГБ##smax", "Max GB##smax"), &exportServerMaxRamGb_, exportServerMinRamGb_, 64);
            ImGui::Checkbox(i18n::Tr("Флаги G1GC (Aikar)", "G1GC flags (Aikar)"), &exportServerAikar_);
            ImGui::Spacing();
            ImGui::BeginChild("##srv_mods", ImVec2(-1, 165), true);
            for (auto& m : exportServerMods_) {
                std::string label = m.filename + (m.likelyClientOnly ? i18n::Tr("  [клиентский?]", "  [client-only?]") : "");
                ImGui::Checkbox(label.c_str(), &m.include);
            }
            ImGui::EndChild();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Separator();
    ImGui::Spacing();
    if (ImGui::Button(i18n::Tr("Подробный гайд...", "Full guide..."), ImVec2(154, 36))) {
        activeModal_ = ActiveModal::NetworkGuide;
    }
    if (exportUiMode_ == 0) {
        ImGui::SameLine(W - 386.0f);
        if (ImGui::Button(i18n::Tr("Закрыть", "Close"), ImVec2(100, 36))) activeModal_ = ActiveModal::None;
        ImGui::SameLine(0, 10);
        ImGui::BeginDisabled(tasks_.IsBusy());
        const bool isServing = shareServer_.IsRunning();
        if (ImGui::Button(isServing
                              ? i18n::Tr("Обновить раздачу", "Update & Restart Share")
                              : i18n::Tr("Подготовить и запустить", "Prepare & Start Sharing"),
                          ImVec2(252, 36))) {
            const config::InstanceConfig instCopy = *inst;
            const fs::path instDir = config::GetInstanceDir(rootDir_, instCopy);
            const fs::path manifestDir = rootDir_ / "shared_manifests" / core::Utf8ToPath(instCopy.id);
            const fs::path legacyDir = rootDir_ / "shared_packs" / core::Utf8ToPath(instCopy.id);
            const std::string ip = core::Trim(easyShareIpBuf_).empty() ? "127.0.0.1" : core::Trim(easyShareIpBuf_);
            const int port = std::clamp(easySharePort_, 1, 65535);
            const std::string token = core::Trim(easyShareTokenBuf_);
            const std::string ver = core::Trim(exportPackVerBuf_).empty()
                ? (instCopy.packVersion.empty() ? "1.0.0" : instCopy.packVersion)
                : core::Trim(exportPackVerBuf_);

            exporter::ClientExportOptions opts;
            opts.outputDir = manifestDir;
            opts.baseUrl = "http://" + ip + ":" + std::to_string(port) + "/pack/";
            opts.packVersion = ver;
            opts.trackedDirs = {"mods", "config", "resourcepacks"};
            opts.copyFiles = false;

            tasks_.StartTask(i18n::Tr("Подготовка раздачи", "Preparing pack share"), [this, instCopy, instDir, manifestDir, legacyDir, opts, port, token, ip, ver](core::TaskManager& tm, std::stop_token st) {
                std::error_code rmEc;
                if (fs::exists(legacyDir, rmEc)) {
                    fs::remove_all(legacyDir, rmEc);
                    core::log::Info("PackShare", "Cleaned up legacy shared_packs folder: " + core::PathToUtf8(legacyDir));
                }
                const auto res = exporter::ExportClientPack(instCopy, instDir, opts, [&](float pr, const std::string& txt) { tm.SetProgress(pr, txt); }, st);
                if (st.stop_requested()) return;
                tm.PostUiEvent([this, res, instId = instCopy.id, instDir, port, token, ip, ver]() {
                    if (!res.ok) {
                        ShowToast(i18n::Tr("Ошибка экспорта", "Export failed"), res.error, true);
                        return;
                    }
                    if (auto* target = config_.FindInstance(instId)) {
                        target->packVersion = ver;
                        SaveConfig();
                    }
                    std::string srvErr;
                    if (shareServer_.Start(instDir, port, token, srvErr, res.manifestPath, {"mods", "config", "resourcepacks"})) {
                        const std::string url = "http://" + ip + ":" + std::to_string(shareServer_.ActivePort()) + "/pack/manifest.json";
                        CopyTextToClipboard(url);
                        ShowToast(i18n::Tr("Раздача запущена (zero-copy)!", "Sharing started (zero-copy)!"),
                                  std::string(i18n::Tr("Ссылка скопирована: ", "Copied link: ")) + url);
                    } else {
                        ShowToast(i18n::Tr("Не удалось запустить сервер", "Failed to start server"), srvErr, true);
                    }
                });
            });
        }
        ImGui::EndDisabled();
    } else {
        ImGui::SameLine(W - 268.0f);
        if (ImGui::Button(i18n::Tr("Отмена", "Cancel"), ImVec2(106, 36))) activeModal_ = ActiveModal::None;
        ImGui::SameLine(0, 10);
        ImGui::BeginDisabled(core::Trim(exportOutDirBuf_).empty() || tasks_.IsBusy());
        if (ImGui::Button(i18n::Tr("Экспортировать", "Export"), ImVec2(132, 36))) {
            const config::InstanceConfig instCopy = *inst;
            const fs::path instDir = config::GetInstanceDir(rootDir_, instCopy);
            const fs::path outDir = core::Utf8ToPath(core::Trim(exportOutDirBuf_));
            if (exportMode_ == 0) {
                exporter::ClientExportOptions opts;
                opts.outputDir = outDir;
                opts.baseUrl = core::Trim(exportBaseUrlBuf_);
                opts.packVersion = core::Trim(exportPackVerBuf_);
                opts.trackedDirs.clear();
                if (exportDirMods_) opts.trackedDirs.push_back("mods");
                if (exportDirConfig_) opts.trackedDirs.push_back("config");
                if (exportDirResourcePacks_) opts.trackedDirs.push_back("resourcepacks");
                tasks_.StartTask(i18n::Tr("Экспорт сборки", "Exporting pack"), [this, instCopy, instDir, opts, outDir](core::TaskManager& tm, std::stop_token st) {
                    const auto res = exporter::ExportClientPack(instCopy, instDir, opts, [&](float pr, const std::string& txt) { tm.SetProgress(pr, txt); }, st);
                    tm.PostUiEvent([this, res, outDir]() {
                        if (res.ok) { ShowToast(i18n::Tr("Экспорт завершён", "Export complete"), std::string(i18n::Tr("Файлов: ", "Files: ")) + std::to_string(res.filesExported)); OpenPathInShell(outDir); }
                        else ShowToast(i18n::Tr("Ошибка экспорта", "Export failed"), res.error, true);
                    });
                });
            } else {
                exporter::ServerExportOptions opts{outDir, exportServerMinRamGb_, exportServerMaxRamGb_, exportServerAikar_, exportServerMods_};
                tasks_.StartTask(i18n::Tr("Экспорт сервера", "Exporting server"), [this, instCopy, instDir, opts, outDir](core::TaskManager& tm, std::stop_token st) {
                    const auto res = exporter::ExportServerPack(instCopy, instDir, opts, [&](float pr, const std::string& txt) { tm.SetProgress(pr, txt); }, st);
                    tm.PostUiEvent([this, res, outDir]() {
                        if (res.ok) { ShowToast(i18n::Tr("Серверный пакет готов", "Server pack ready"), i18n::Tr("start.sh создан с Unix LF.", "start.sh created with Unix LF.")); OpenPathInShell(outDir); }
                        else ShowToast(i18n::Tr("Ошибка экспорта", "Export failed"), res.error, true);
                    });
                });
            }
            activeModal_ = ActiveModal::None;
        }
        ImGui::EndDisabled();
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void LauncherUI::RenderModalSettings(const ThemeConfig& t, float alpha, float yOffset) {
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const float W = std::min(760.0f, disp.x - 80.0f);
    const float H = std::min(670.0f, disp.y - 40.0f);
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 0.98f));
    ImGui::Begin("##ModalSettings", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 wMin = ImGui::GetWindowPos();
    const ImVec2 wMax(wMin.x + W, wMin.y + H);

    // Vivid 4K settings background photo blended naturally into the interface!
    if (activeSettingsBgTex_.IsValid()) {
        DrawCoverImage(dl, activeSettingsBgTex_, wMin, wMax, t.isDark ? 0.58f : 0.52f, t.childRounding);
        // Directional readability scrim (stronger on left behind text, airy on right so art shines!)
        dl->AddRectFilledMultiColor(
            wMin, wMax,
            ToCol32(t.cardBg, t.isDark ? 0.86f : 0.86f),
            ToCol32(t.cardBg, t.isDark ? 0.42f : 0.40f),
            ToCol32(t.cardBg, t.isDark ? 0.52f : 0.48f),
            ToCol32(t.cardBg, t.isDark ? 0.88f : 0.88f));
    }
    dl->AddRect(wMin, wMax, ToCol32(t.borderAccent), t.childRounding, ImDrawFlags_None, 1.5f);

    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Настройки", "Settings"));
    ImGui::PopFont();
    ImGui::Separator();

    // Transparent body so the 4K settings photo shows beautifully behind controls!
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##set_body", ImVec2(-1, H - 122.0f), false);
    if (ImGui::BeginTabBar("##settings_tabs")) {
        if (ImGui::BeginTabItem(i18n::Tr("Оформление", "Appearance"))) {
            ImGui::Spacing();
            RenderThemePickerGrid(t, W - 64.0f);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(i18n::Tr("Основные", "General"))) {
            ImGui::Spacing();
            ImGui::TextUnformatted(i18n::Tr("Язык интерфейса / Language:", "Interface Language:"));
            ImGui::SameLine(0, 12);
            RenderLanguageSwitchPills(t, "set_lang");
            ImGui::Spacing();

            if (!externalNicknames_.empty()) {
                ImGui::SetNextItemWidth(340.0f);
                if (ImGui::BeginCombo("##s_nick_imp", i18n::Tr("Подставить ник из другого лаунчера...", "Use nickname from another launcher..."))) {
                    for (const auto& sug : externalNicknames_) {
                        const std::string itemLabel = sug.launcherName + ": " + sug.nickname;
                        if (ImGui::Selectable(itemLabel.c_str())) {
                            CopyToBuf(playerNameBuf_, sizeof(playerNameBuf_), sug.nickname);
                            CopyToBuf(bottomNickBuf_, sizeof(bottomNickBuf_), sug.nickname);
                            config_.playerName = sug.nickname;
                            ShowToast(i18n::Tr("Ник обновлён", "Nickname updated"), sug.nickname);
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::Spacing();
            }

            ImGui::TextUnformatted(i18n::Tr("Память по умолчанию (ОЗУ):", "Default memory allocation (RAM):"));
            {
                static constexpr std::array<int, 5> kPresets = {4096, 6144, 8192, 12288, 16384};
                bool firstPreset = true;
                for (int mb : kPresets) {
                    if (mb > systemRamMb_) continue;
                    if (!firstPreset) ImGui::SameLine(0, 8);
                    firstPreset = false;
                    const bool active = (config_.defaultRamMb == mb);
                    if (active) {
                        ImGui::PushStyleColor(ImGuiCol_Button, t.accentPrimary);
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, t.accentPrimary);
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
                    }
                    char pl[24];
                    std::snprintf(pl, sizeof(pl), i18n::IsEn() ? "%d GB##sr" : "%d ГБ##sr", mb / 1024);
                    if (ImGui::Button(pl, ImVec2(66, 28))) {
                        config_.defaultRamMb = mb;
                    }
                    if (active) ImGui::PopStyleColor(3);
                }
            }
            ImGui::SetNextItemWidth(std::min(460.0f, W - 96.0f));
            ImGui::SliderInt("##s_ram", &config_.defaultRamMb, 1024, systemRamMb_, i18n::IsEn() ? "%d MB" : "%d МБ");
            ImGui::Spacing();

            ImGui::TextUnformatted(i18n::Tr("Путь к Java:", "Java path:"));
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##jpath", javaPathBuf_, sizeof(javaPathBuf_));
            if (!detectedJavas_.empty()) {
                ImGui::SetNextItemWidth(-1);
                if (ImGui::BeginCombo("##s_jcombo", i18n::Tr("Выбрать установленную Java...", "Pick detected Java runtime..."))) {
                    for (const auto& j : detectedJavas_) {
                        if (ImGui::Selectable((j.label + " — " + j.path).c_str())) {
                            CopyToBuf(javaPathBuf_, sizeof(javaPathBuf_), j.path);
                        }
                    }
                    ImGui::EndCombo();
                }
            }
            ImGui::Spacing();
            ImGui::TextUnformatted(i18n::Tr("Аргументы JVM по умолчанию:", "Default JVM arguments:"));
            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint("##jvm", "-XX:+UseG1GC -XX:+UnlockExperimentalVMOptions", jvmArgsBuf_, sizeof(jvmArgsBuf_));
            ImGui::SetNextItemWidth(360.0f);
            if (ImGui::BeginCombo("##s_jvm_imp", i18n::Tr("Импорт аргументов из...", "Import JVM args from..."))) {
                bool anyItem = false;
                for (const auto& inst : config_.instances) {
                    if (core::Trim(inst.customJvmArgs).empty()) continue;
                    anyItem = true;
                    if (ImGui::Selectable((std::string(i18n::Tr("Сборка: ", "Instance: ")) + inst.name).c_str())) {
                        CopyToBuf(jvmArgsBuf_, sizeof(jvmArgsBuf_), inst.customJvmArgs);
                        config_.defaultJvmArgs = inst.customJvmArgs;
                        ShowToast(i18n::Tr("Аргументы импортированы", "JVM args imported"), inst.name);
                    }
                }
                for (const auto& preset : externalJvmPresets_) {
                    anyItem = true;
                    std::string label = preset.sourceLabel;
                    if (preset.ramMb > 0) label += " (" + std::to_string(preset.ramMb) + i18n::Tr(" МБ)", " MB)");
                    if (ImGui::Selectable(label.c_str())) {
                        if (!preset.jvmArgs.empty() && importer::HasRiskyJvmArgs(preset.jvmArgs)) {
                            ShowToast(i18n::Tr("Пропущены тяжёлые JVM-флаги", "Skipped risky JVM flags"),
                                      i18n::Tr("В пресете найдены ZGC/AlwaysPreTouch — они могут просаживать FPS и забивать swap. Оставлены безопасные настройки.",
                                               "Preset contains ZGC/AlwaysPreTouch which can drop FPS and fill swap. Keeping safe settings instead."),
                                      true);
                        } else if (!preset.jvmArgs.empty()) {
                            CopyToBuf(jvmArgsBuf_, sizeof(jvmArgsBuf_), preset.jvmArgs);
                            config_.defaultJvmArgs = preset.jvmArgs;
                            ShowToast(i18n::Tr("Аргументы импортированы", "JVM args imported"), preset.sourceLabel);
                        }
                        if (preset.ramMb >= 1024 && preset.ramMb <= systemRamMb_) {
                            config_.defaultRamMb = preset.ramMb;
                        }
                    }
                }
                if (!anyItem) {
                    ImGui::TextDisabled("%s", i18n::Tr("Нет доступных пресетов", "No presets found"));
                }
                ImGui::EndCombo();
            }
            ImGui::Spacing();
            ImGui::TextUnformatted(i18n::Tr("Свой UUID игрока (необязательно):", "Custom player UUID (optional):"));
            ImGui::SetNextItemWidth(std::min(360.0f, W - 260.0f));
            ImGui::InputTextWithHint("##cuuid", i18n::Tr("Пусто = авто-UUID из ника", "Empty = auto-UUID from nickname"), customUuidBuf_, sizeof(customUuidBuf_));
            if (!externalNicknames_.empty()) {
                bool anyUuid = false;
                for (const auto& sug : externalNicknames_) {
                    if (!sug.uuid.empty()) { anyUuid = true; break; }
                }
                if (anyUuid) {
                    ImGui::SameLine(0, 8);
                    ImGui::SetNextItemWidth(190.0f);
                    if (ImGui::BeginCombo("##s_uuid_imp", i18n::Tr("Взять из лаунчера...", "From launcher..."))) {
                        for (const auto& sug : externalNicknames_) {
                            if (sug.uuid.empty()) continue;
                            const std::string itemLabel = sug.launcherName + ": " + sug.nickname;
                            if (ImGui::Selectable(itemLabel.c_str())) {
                                CopyToBuf(customUuidBuf_, sizeof(customUuidBuf_), sug.uuid);
                                ShowToast(i18n::Tr("UUID подставлен", "UUID filled in"), sug.uuid);
                            }
                        }
                        ImGui::EndCombo();
                    }
                }
            }
            ImGui::Spacing();
            ImGui::Checkbox(i18n::Tr("Оффлайн-режим для Open to LAN (автомод LAN Server Properties)", "Offline mode for Open to LAN (auto-install LAN Server Properties)"), &config_.offlineLanEnabled);
            ImGui::Checkbox(i18n::Tr("Сворачивать в трей во время игры", "Minimize to tray while playing"), &config_.minimizeToTrayOnLaunch);
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            if (ImGui::Button(i18n::Tr("Открыть лог лаунчера", "Open launcher log"), ImVec2(220, 32))) {
                const fs::path logPath = core::log::GetLogPath();
                std::error_code lec;
                if (!logPath.empty() && fs::is_regular_file(logPath, lec)) {
                    const std::wstring args = L"/select,\"" + logPath.wstring() + L"\"";
                    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
                } else {
                    const fs::path logsDir = rootDir_ / "logs";
                    fs::create_directories(logsDir, lec);
                    OpenPathInShell(logsDir);
                }
            }
            ImGui::SameLine(0, 12);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(t.statusError.x, t.statusError.y, t.statusError.z, 0.16f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(t.statusError.x, t.statusError.y, t.statusError.z, 0.32f));
            ImGui::PushStyleColor(ImGuiCol_Text, t.statusError);
            if (ImGui::Button(i18n::Tr("Удалить Apex Native MC...", "Uninstall Apex Native MC..."), ImVec2(240, 32))) {
                const fs::path uninstExe = appDir_ / L"Uninstall.exe";
                std::error_code ec;
                if (fs::is_regular_file(uninstExe, ec)) {
                    ShellExecuteW(nullptr, L"open", uninstExe.c_str(), L"--uninstall", appDir_.c_str(), SW_SHOWNORMAL);
                    if (callbacks_.requestExit) callbacks_.requestExit();
                } else {
                    uninstallDeleteUserData_ = false;
                    activeModal_ = ActiveModal::UninstallSelf;
                }
            }
            ImGui::PopStyleColor(3);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(i18n::Tr("Обновления", "Updates"))) {
            ImGui::Spacing();
            ImGui::TextUnformatted(i18n::Tr("Адрес обновлений лаунчера (update_manifest.json):", "Launcher update URL (update_manifest.json):"));
            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint("##upd_url", "http://100.64.0.10:8080/updates/update_manifest.json", updateUrlBuf_, sizeof(updateUrlBuf_));
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(t.accentPrimary.x, t.accentPrimary.y, t.accentPrimary.z, 0.10f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 10));
            ImGui::BeginChild("##upd_guide", ImVec2(-1, 0),
                              ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            ImGui::PushFont(fontSmall_);
            ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Как работают обновления:", "How updates work:"));
            ImGui::TextWrapped("%s", i18n::Tr(
                "Укажите HTTP-ссылку на update_manifest.json (создаётся через ApexPublisher.exe). Лаунчер проверяет её при каждом старте.",
                "Set an HTTP URL to update_manifest.json (generated via ApexPublisher.exe). The launcher checks it on every startup."));
            ImGui::PopFont();
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            ImGui::Spacing();
            if (ImGui::Button(checkingUpdate_ ? i18n::Tr("Проверка...", "Checking...") : i18n::Tr("Проверить обновления сейчас", "Check for updates now"), ImVec2(240, 34)) && !checkingUpdate_) {
                config_.updateManifestUrl = core::Trim(updateUrlBuf_);
                SaveConfig();
                CheckForUpdatesAsync(true);
            }
            ImGui::Spacing();
            ImGui::TextColored(t.textMuted, "%s %s", i18n::Tr("Текущая версия:", "Current version:"), app::kAppVersionDisplay);
            ImGui::EndTabItem();
        }
        if (auto* inst = GetSelectedInstance(); inst && ImGui::BeginTabItem(i18n::Tr("Сборка", "Instance"))) {
            ImGui::Spacing();
            ImGui::TextColored(t.textSecondary, "%s %s", i18n::Tr("Активная сборка:", "Active instance:"), inst->name.c_str());
            ImGui::Spacing();
            if (ImGui::Button(i18n::Tr("Открыть редактор сборки...", "Open instance editor..."), ImVec2(250, 36))) {
                OpenEditInstanceModal(*inst);
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Separator();
    ImGui::Spacing();
    ImGui::SetCursorPosX(W - 252.0f);
    if (ImGui::Button(i18n::Tr("Закрыть", "Close"), ImVec2(106, 36))) activeModal_ = ActiveModal::None;
    ImGui::SameLine(0, 10);
    if (ImGui::Button(i18n::Tr("Сохранить", "Save"), ImVec2(114, 36))) {
        const std::string rawUuid = core::Trim(customUuidBuf_);
        if (!rawUuid.empty() && !config::IsValidUuidString(rawUuid)) {
            ShowToast(i18n::Tr("Неверный формат UUID", "Invalid UUID format"),
                      i18n::Tr("Укажите 32 hex-символа или UUID вида xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx.",
                               "Enter 32 hex characters or dashed UUID format."), true);
        } else {
            config_.customUuid = rawUuid.empty() ? "" : config::NormalizeUuidString(rawUuid);
            CopyToBuf(customUuidBuf_, sizeof(customUuidBuf_), config_.customUuid);
            config_.javaPath = core::Trim(javaPathBuf_);
            config_.defaultJvmArgs = core::Trim(jvmArgsBuf_);
            config_.updateManifestUrl = core::Trim(updateUrlBuf_);
            SaveConfig();
            activeModal_ = ActiveModal::None;
            ShowToast(i18n::Tr("Настройки сохранены", "Settings saved"));
        }
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void LauncherUI::RenderModalConfirmDelete(const ThemeConfig& t, float alpha, float yOffset) {
    auto* inst = GetSelectedInstance();
    if (!inst) { activeModal_ = ActiveModal::None; return; }

    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    constexpr float W = 440.0f;
    constexpr float H = 200.0f;
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 1.0f));
    ImGui::Begin("##ModalDel", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::GetWindowDrawList()->AddRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + W, ImGui::GetWindowPos().y + H),
                                        ToCol32(t.statusError), t.childRounding, ImDrawFlags_None, 1.5f);
    ImGui::PushFont(fontBold_);
    ImGui::TextUnformatted(i18n::Tr("Удалить сборку из списка?", "Remove instance from list?"));
    ImGui::PopFont();
    ImGui::Spacing();
    ImGui::TextWrapped(i18n::Tr("Сборка «%s» исчезнет из списка. Папка на диске останется нетронутой.", "\"%s\" will be removed from the list. Its folder on disk stays untouched."), inst->name.c_str());

    ImGui::SetCursorPos(ImVec2(W - 246.0f, H - 56.0f));
    if (ImGui::Button(i18n::Tr("Отмена", "Cancel"), ImVec2(106, 36))) activeModal_ = ActiveModal::None;
    ImGui::SameLine(0, 10);
    ImGui::PushStyleColor(ImGuiCol_Button, t.statusError);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    if (ImGui::Button(i18n::Tr("Удалить", "Remove"), ImVec2(106, 36))) {
        const std::string targetId = inst->id;
        config_.instances.erase(
            std::remove_if(config_.instances.begin(), config_.instances.end(),
                           [&](const config::InstanceConfig& c) { return c.id == targetId; }),
            config_.instances.end());
        config_.selectedInstanceId = config_.instances.empty() ? "" : config_.instances.front().id;
        prevSelectedId_.clear();
        SaveConfig();
        RefreshSelectedInstanceData();
        activeModal_ = ActiveModal::None;
        ShowToast(i18n::Tr("Сборка удалена из списка", "Instance removed from list"));
    }
    ImGui::PopStyleColor(2);

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void LauncherUI::RenderModalUpdateAvailable(const ThemeConfig& t, float alpha, float yOffset) {
    if (!pendingUpdate_.has_value()) { activeModal_ = ActiveModal::None; return; }
    const auto& upd = *pendingUpdate_;

    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    constexpr float W = 500.0f;
    constexpr float H = 340.0f;
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 1.0f));
    ImGui::Begin("##ModalUpdate", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::GetWindowDrawList()->AddRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + W, ImGui::GetWindowPos().y + H),
                                        ToCol32(t.accentPrimary), t.childRounding, ImDrawFlags_None, 1.5f);
    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.textAccent, i18n::Tr("Доступно обновление: %s", "Update available: %s"), upd.version.c_str());
    ImGui::PopFont();
    ImGui::TextColored(t.textSecondary, i18n::Tr("Текущая версия: %s", "Current version: %s"), app::kAppVersionDisplay);
    ImGui::Separator();

    ImGui::BeginChild("##upd_body", ImVec2(-1, H - 140.0f), true);
    ImGui::TextWrapped("%s", upd.changelog.empty() ? i18n::Tr("Улучшения стабильности и исправления.", "Stability improvements and bug fixes.") : upd.changelog.c_str());
    ImGui::EndChild();
    if (downloadingUpdate_) {
        ImGui::ProgressBar(updateProgress_, ImVec2(-1, 14), updateStatusText_.c_str());
    }

    ImGui::Separator();
    ImGui::Spacing();
    ImGui::SetCursorPosX(W - 336.0f);
    ImGui::BeginDisabled(downloadingUpdate_);
    if (ImGui::Button(i18n::Tr("Позже", "Later"), ImVec2(100, 36))) activeModal_ = ActiveModal::None;
    ImGui::SameLine(0, 10);
    if (ImGui::Button(i18n::Tr("Обновить и перезапустить", "Update & restart"), ImVec2(204, 36))) {
        downloadingUpdate_ = true;
        updateProgress_ = 0.0f;
        updateStatusText_ = i18n::Tr("Подготовка...", "Preparing...");
        const updater::UpdateManifest manifestCopy = upd;
        const fs::path exePath = appDir_ / L"ApexNativeMC.exe";
        RunBgThread([this, manifestCopy, exePath](std::stop_token st) {
            std::string err;
            const bool ok = updater::DownloadAndScheduleSelfUpdate(
                manifestCopy, exePath,
                [this](float pr, const std::string& txt) {
                    tasks_.PostUiEvent([this, pr, txt]() { updateProgress_ = pr; updateStatusText_ = txt; });
                },
                err, st);
            if (st.stop_requested()) return;
            tasks_.PostUiEvent([this, ok, err]() {
                if (ok && callbacks_.requestExit) callbacks_.requestExit();
                else { downloadingUpdate_ = false; ShowToast(i18n::Tr("Не удалось обновиться", "Update failed"), err, true); }
            });
        });
    }
    ImGui::EndDisabled();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void LauncherUI::RenderModalCrashReport(const ThemeConfig& t, float alpha, float yOffset) {
    if (!lastCrashDiagnosis_.has_value()) { activeModal_ = ActiveModal::None; return; }
    const auto& d = *lastCrashDiagnosis_;

    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    constexpr float W = 620.0f;
    constexpr float H = 460.0f;
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 1.0f));
    ImGui::Begin("##ModalCrash", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::GetWindowDrawList()->AddRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + W, ImGui::GetWindowPos().y + H),
                                        ToCol32(t.statusError), t.childRounding, ImDrawFlags_None, 1.5f);

    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.statusError, i18n::Tr("Причина сбоя: %s", "Crash cause: %s"), d.title.c_str());
    ImGui::PopFont();
    ImGui::TextColored(t.textMuted, i18n::Tr("Код завершения: %u", "Exit code: %u"), d.exitCode);
    ImGui::Separator();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##crash_body", ImVec2(-1, H - 140.0f), false);
    ImGui::Spacing();
    ImGui::TextWrapped("%s", d.explanation.c_str());
    if (!d.suspectMod.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(t.statusWarning, i18n::Tr("Подозрительный мод / ID: %s", "Suspect mod / ID: %s"), d.suspectMod.c_str());
    }
    if (!d.excerpt.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(t.textSecondary, "%s", i18n::Tr("Ключевые строки из лога:", "Key log lines:"));
        ImGui::PushFont(fontMono_);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(t.windowBg.x, t.windowBg.y, t.windowBg.z, 0.85f));
        ImGui::BeginChild("##crash_excerpt", ImVec2(-1, 180), true);
        ImGui::TextUnformatted(d.excerpt.c_str());
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Separator();
    ImGui::Spacing();
    if (!d.crashReportPath.empty()) {
        if (ImGui::Button(i18n::Tr("Открыть крашлог", "Open crash report"), ImVec2(150, 36))) OpenPathInShell(d.crashReportPath);
        ImGui::SameLine(0, 10);
    }
    if (!d.latestLogPath.empty()) {
        if (ImGui::Button(i18n::Tr("Открыть latest.log", "Open latest.log"), ImVec2(150, 36))) OpenPathInShell(d.latestLogPath);
    }
    ImGui::SameLine(W - 154.0f);
    if (ImGui::Button(i18n::Tr("Закрыть", "Close"), ImVec2(106, 36))) activeModal_ = ActiveModal::None;

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void LauncherUI::RenderModalNetworkGuide(const ThemeConfig& t, float alpha, float yOffset) {
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    constexpr float W = 680.0f;
    constexpr float H = 520.0f;
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 1.0f));
    ImGui::Begin("##ModalNetGuide", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::GetWindowDrawList()->AddRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + W, ImGui::GetWindowPos().y + H),
                                        ToCol32(t.borderAccent), t.childRounding, ImDrawFlags_None, 1.5f);
    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Гайд: сетевые сборки и синхронизация", "Guide: Network Modpacks & Sync"));
    ImGui::PopFont();
    ImGui::Separator();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("##ng_body", ImVec2(-1, H - 122.0f), false);
    if (ImGui::BeginTabBar("##ng_tabs")) {
        if (ImGui::BeginTabItem(i18n::Tr("Как это работает", "How It Works"))) {
            ImGui::Spacing();
            ImGui::TextWrapped("%s", i18n::Tr(
                "Сетевая сборка работает через простой HTTP-сервер и файл manifest.json. При каждом нажатии «Играть» лаунчер сравнивает локальные файлы с манифестом по SHA-256 и обновляет только то, что изменилось.",
                "Network packs work over a plain HTTP server and a manifest.json file. Every time you hit Play, the launcher compares local files by SHA-256 and downloads only what changed."));
            ImGui::Spacing();
            ImGui::TextColored(t.statusReady, "%s", i18n::Tr("Синхронизируются (управляются сборкой):", "Synced (managed by the pack):"));
            ImGui::BulletText("mods/  (%s)", i18n::Tr("добавляются новые, обновляются изменённые, удаляются лишние", "adds new, updates changed, removes extras"));
            ImGui::BulletText("config/");
            ImGui::BulletText("resourcepacks/");
            ImGui::Spacing();
            ImGui::TextColored(t.textAccent, "%s", i18n::Tr("Никогда не перезаписываются:", "Never overwritten:"));
            ImGui::BulletText("saves/, screenshots/, logs/, shaderpacks/, journeymap/, xaero/");
            ImGui::BulletText("options.txt, servers.dat, sodium/embeddium/iris/oculus options");
            ImGui::Spacing();
            ImGui::TextWrapped("%s", i18n::Tr(
                "Версию Minecraft и NeoForge лаунчер считывает прямо из manifest.json и скачивает автоматически — отдельно ничего ставить не нужно.",
                "Minecraft and NeoForge versions are read straight from manifest.json and downloaded automatically."));
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(i18n::Tr("Выложить сборку", "Share a Pack"))) {
            ImGui::Spacing();
            ImGui::TextWrapped("%s", i18n::Tr(
                "1. Что нужно: общая сеть с другом (проще всего бесплатный Tailscale) или любой Linux VPS / домашний роутер.\n\n"
                "2. Откройте нужную сборку → нажмите «Выложить сборку».\n\n"
                "3. Выберите режим «Для игроков (manifest.json)», укажите папку вывода и ваш базовый URL, например:\n   http://100.64.0.10:8080/pack/\n   (где 100.64.0.10 — ваш IP из Tailscale или локальной сети).\n\n"
                "4. В папке вывода появятся manifest.json и папки mods/ config/ resourcepacks/. Запустите простой HTTP-сервер прямо внутри этой папки:\n\n"
                "5. Отправьте другу ссылку вида http://100.64.0.10:8080/manifest.json.",
                "1. Requirements: a shared network with your friend (Tailscale is the easiest free option) or any Linux VPS / LAN.\n\n"
                "2. Select your instance → click \"Export pack\".\n\n"
                "3. Choose \"Players (manifest.json)\", pick an output folder, and set your base URL, e.g.:\n   http://100.64.0.10:8080/pack/\n   (where 100.64.0.10 is your Tailscale or LAN IP).\n\n"
                "4. The output folder will contain manifest.json plus mods/, config/, resourcepacks/. Host it with a simple HTTP server:\n\n"
                "5. Send your friend the link: http://100.64.0.10:8080/manifest.json."));
            ImGui::Spacing();
            ImGui::PushFont(fontMono_);
            ImGui::TextColored(t.textAccent, "python -m http.server 8080");
            ImGui::PopFont();
            if (ImGui::Button(i18n::Tr("Скопировать команду сервера", "Copy server command"), ImVec2(236, 32))) {
                ImGui::SetClipboardText("python -m http.server 8080");
                ShowToast(i18n::Tr("Скопировано", "Copied"), "python -m http.server 8080");
            }
            ImGui::Spacing();
            ImGui::TextColored(t.textMuted, "%s", i18n::Tr(
                "Совет: режим «Для Linux-сервера (start.sh)» позволяет снять галочки с клиентских модов и сразу получить готовый скрипт запуска.",
                "Tip: \"Linux server (start.sh)\" mode lets you uncheck client-only mods and generates a ready start.sh script."));
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(i18n::Tr("Скачать сборку", "Join a Pack"))) {
            ImGui::Spacing();
            ImGui::TextWrapped("%s", i18n::Tr(
                "1. Установите Tailscale (или подключитесь к той же локальной сети), чтобы видеть адрес хоста.\n\n"
                "2. В левом меню нажмите «Сетевая сборка».\n\n"
                "3. Вставьте ссылку на manifest.json (например, http://100.64.0.10:8080/manifest.json) и при необходимости токен доступа.\n\n"
                "4. Нажмите «Проверить адрес» — лаунчер покажет название, версию и количество файлов.\n\n"
                "5. Нажмите «Добавить», затем «Играть»: Apex Native MC сам подтянет Minecraft, NeoForge, моды и конфиги.",
                "1. Join the same Tailscale network (or LAN) so the host IP is reachable.\n\n"
                "2. Click \"Network pack\" in the left sidebar.\n\n"
                "3. Paste the manifest.json URL (e.g. http://100.64.0.10:8080/manifest.json) and token if required.\n\n"
                "4. Click \"Verify URL\" — the launcher displays the pack name, version, and file count.\n\n"
                "5. Click \"Add\" and then \"Play\": Apex Native MC downloads Minecraft, NeoForge, mods, and configs automatically."));
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Separator();
    ImGui::Spacing();
    ImGui::SetCursorPosX(W - 140.0f);
    if (ImGui::Button(i18n::Tr("Закрыть", "Close"), ImVec2(114, 36))) activeModal_ = ActiveModal::None;

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void LauncherUI::RenderModalUninstallSelf(const ThemeConfig& t, float alpha, float yOffset) {
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    constexpr float W = 470.0f;
    constexpr float H = 236.0f;
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 1.0f));
    ImGui::Begin("##ModalUninstSelf", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::GetWindowDrawList()->AddRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + W, ImGui::GetWindowPos().y + H),
                                        ToCol32(t.statusError), t.childRounding, ImDrawFlags_None, 1.5f);
    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.statusError, "%s", i18n::Tr("Удалить Apex Native MC?", "Uninstall Apex Native MC?"));
    ImGui::PopFont();
    ImGui::Spacing();
    ImGui::TextWrapped("%s", i18n::Tr(
        "Будут удалены файлы приложения, ассеты, ярлыки и запись из списка программ Windows.",
        "This removes app files, assets, shortcuts, and the Windows uninstall entry."));
    ImGui::Spacing();
    ImGui::Checkbox(i18n::Tr("Также удалить сборки, миры и настройки", "Also delete modpacks, worlds, and settings"), &uninstallDeleteUserData_);

    ImGui::SetCursorPos(ImVec2(W - 252.0f, H - 56.0f));
    if (ImGui::Button(i18n::Tr("Отмена", "Cancel"), ImVec2(106, 36))) activeModal_ = ActiveModal::None;
    ImGui::SameLine(0, 10);
    ImGui::PushStyleColor(ImGuiCol_Button, t.statusError);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    if (ImGui::Button(i18n::Tr("Удалить", "Uninstall"), ImVec2(114, 36))) {
        ExecutePortableSelfUninstall();
    }
    ImGui::PopStyleColor(2);

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void LauncherUI::RenderModalOfflineLaunchPrompt(const ThemeConfig& t, float alpha, float yOffset) {
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    constexpr float W = 510.0f;
    constexpr float H = 250.0f;
    ImGui::SetNextWindowPos(ImVec2((disp.x - W) * 0.5f, (disp.y - H) * 0.5f + yOffset));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 20));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(t.cardBg.x, t.cardBg.y, t.cardBg.z, 1.0f));
    ImGui::Begin("##ModalOfflineLaunch", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::GetWindowDrawList()->AddRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + W, ImGui::GetWindowPos().y + H),
                                        ToCol32(t.statusWarning), t.childRounding, ImDrawFlags_None, 1.5f);
    ImGui::PushFont(fontBold_);
    ImGui::TextColored(t.statusWarning, "%s", i18n::Tr("Нет связи с сервером сборки", "Pack server unreachable"));
    ImGui::PopFont();
    ImGui::Spacing();
    ImGui::TextWrapped("%s", i18n::Tr(
        "Не удалось проверить обновления сетевой сборки, но локальные моды уже скачаны. Запустить игру без проверки обновлений?",
        "Could not reach the pack server to check updates, but local mods are already installed. Launch offline without syncing?"));
    if (!offlinePromptError_.empty()) {
        ImGui::Spacing();
        ImGui::PushFont(fontSmall_);
        ImGui::TextColored(t.textMuted, "%s", core::TruncateUtf8(offlinePromptError_, 110).c_str());
        ImGui::PopFont();
    }

    ImGui::SetCursorPos(ImVec2(24.0f, H - 56.0f));
    if (ImGui::Button(i18n::Tr("Отмена", "Cancel"), ImVec2(110, 36))) {
        activeModal_ = ActiveModal::None;
    }
    ImGui::SameLine(0, 12);
    ImGui::PushStyleColor(ImGuiCol_Button, t.accentPrimary);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    if (ImGui::Button(i18n::Tr("Запустить локально без проверки обновлений", "Launch locally without sync"), ImVec2(W - 170.0f, 36))) {
        activeModal_ = ActiveModal::None;
        TriggerLaunchSelected(true);
    }
    ImGui::PopStyleColor(2);

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

} // namespace mcl::ui
