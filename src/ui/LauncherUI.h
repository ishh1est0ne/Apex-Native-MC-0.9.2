#pragma once

#include "config/Config.h"
#include "core/TaskManager.h"
#include "discord/DiscordRPC.h"
#include "exporter/PackExporter.h"
#include "importer/PackImporter.h"
#include "installer/MojangInstaller.h"
#include "launcher/GameLauncher.h"
#include "net/PackShareServer.h"
#include "stats/CrashAnalyzer.h"
#include "stats/StatsTracker.h"
#include "sync/SyncManager.h"
#include "ui/Animation.h"
#include "ui/TextureLoader.h"
#include "ui/Theme.h"
#include "updater/AutoUpdater.h"

#include <imgui.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

struct ID3D11Device;

namespace mcl::ui {

struct WindowCallbacks {
    std::function<void()> minimizeToTray;
    std::function<void()> restoreFromTray;
    std::function<void()> requestExit;
    std::function<void(bool dark)> setDarkTitleBar;
    void* hwnd = nullptr;
    ID3D11Device* d3dDevice = nullptr;
};

class LauncherUI {
public:
    explicit LauncherUI(WindowCallbacks callbacks);
    ~LauncherUI();

    void Initialize();
    void TickBackground();
    void Render();
    void Shutdown();

private:
    enum class ActiveModal {
        None,
        CreateLocal,
        AddNetwork,
        ImportPack,
        ExportPack,
        EditInstance,
        Settings,
        ConfirmDelete,
        UpdateAvailable,
        CrashReport,
        NetworkGuide,
        UninstallSelf,
        OfflineLaunchPrompt
    };

    void LoadFonts();
    void LoadThumbnails();
    void EnsureActiveTexturesLoaded(const ThemeConfig& t);
    void ApplyCurrentTheme();
    const ThemeConfig& CurrentTheme() const;
    const Texture* GetThemeThumb(const ThemeConfig& t) const;

    void RenderOnboardingScreen(const ThemeConfig& t, float alpha = 1.0f, float yOffset = 0.0f);
    void RenderSidebar(const ThemeConfig& t, float width, float height);
    void RenderMainWorkspace(const ThemeConfig& t, float x, float width, float height);
    void RenderBottomBar(const ThemeConfig& t, float x, float width, float y, float height);
    void RenderModals(const ThemeConfig& t);
    void RenderToast(const ThemeConfig& t, const ImVec2& disp, float bottomBarH);

    void RenderModalCreateLocal(const ThemeConfig& t, float alpha, float yOffset);
    void RenderModalAddNetwork(const ThemeConfig& t, float alpha, float yOffset);
    void RenderModalImportPack(const ThemeConfig& t, float alpha, float yOffset);
    void RenderModalExportPack(const ThemeConfig& t, float alpha, float yOffset);
    void RenderModalEditInstance(const ThemeConfig& t, float alpha, float yOffset);
    void RenderModalSettings(const ThemeConfig& t, float alpha, float yOffset);
    void RenderModalConfirmDelete(const ThemeConfig& t, float alpha, float yOffset);
    void RenderModalUpdateAvailable(const ThemeConfig& t, float alpha, float yOffset);
    void RenderModalCrashReport(const ThemeConfig& t, float alpha, float yOffset);
    void RenderModalNetworkGuide(const ThemeConfig& t, float alpha, float yOffset);
    void RenderModalUninstallSelf(const ThemeConfig& t, float alpha, float yOffset);
    void RenderModalOfflineLaunchPrompt(const ThemeConfig& t, float alpha, float yOffset);

    void RefreshDetectedAdapters();

    void RenderLanguageSwitchPills(const ThemeConfig& t, const char* idPrefix);
    void SetLanguageAndRefresh(const std::string& langCode, bool saveNow);
    void ExecutePortableSelfUninstall();

    void RenderThemePickerGrid(const ThemeConfig& active, float availW);
    void OpenEditInstanceModal(const config::InstanceConfig& inst);

    void SelectInstance(const std::string& id);
    void RefreshSelectedInstanceData();
    void TriggerNetworkStatusCheck(const config::InstanceConfig& inst);
    void TriggerLaunchSelected(bool skipNetworkSync = false);
    void FetchVersionsAsync();
    void FetchNeoForgeVersionsAsync(const std::string& mcVersion);
    void ScanExternalPacksAsync();
    void CheckForUpdatesAsync(bool manualNotify);
    void RunBgThread(std::function<void(std::stop_token)> fn);
    void PruneFinishedBgThreads();
    void UpdateDiscordIdlePresence();
    void SaveConfig();
    void ShowToast(const std::string& title, const std::string& body = {}, bool isError = false, bool clickableCrash = false);

    std::string BrowseForFolder(const std::string& title);
    void OpenPathInShell(const std::filesystem::path& path);

    config::InstanceConfig* GetSelectedInstance();

    WindowCallbacks callbacks_;
    std::filesystem::path appDir_;
    std::filesystem::path rootDir_;
    config::LauncherConfig config_;
    std::string pendingThemeId_;
    bool showOnboarding_ = false;
    bool onboardingExiting_ = false;
    float onboardingExitT_ = 0.0f;
    float mainEnterT_ = 0.0f;
    int systemRamMb_ = 16384;
    std::vector<config::JavaInstallInfo> detectedJavas_;
    std::vector<importer::ExternalProfileSuggestion> externalNicknames_;
    std::vector<importer::ExternalJvmPreset> externalJvmPresets_;
    size_t suggestedNickIdx_ = 0;
    bool nickBannerDismissed_ = false;

    struct BgTask {
        std::shared_ptr<std::atomic<bool>> finished;
        std::jthread thread;
    };

    core::TaskManager tasks_;
    core::TaskManager metaTasks_;
    std::vector<BgTask> bgThreads_;
    discord::DiscordRPC discord_;
    launcher::GameLauncher gameLauncher_;

    Animator anim_;
    ImVector<ImWchar> glyphRanges_;
    ImFont* fontSmall_ = nullptr;   // 13px native
    ImFont* fontRegular_ = nullptr; // 15.5px native
    ImFont* fontBold_ = nullptr;    // 16.5px native
    ImFont* fontMetric_ = nullptr;  // 22px native
    ImFont* fontTitle_ = nullptr;   // 27px native
    ImFont* fontMono_ = nullptr;    // 13px native

    // Instant thumbnails + lazy 4K active textures
    std::unordered_map<std::string, Texture> themeThumbs_;
    std::string loadedBgAsset_;
    Texture activeBgTex_;
    std::string loadedSettingsBgAsset_;
    Texture activeSettingsBgTex_;

    // Selected instance runtime state
    std::string prevSelectedId_;
    float workspaceFadeTimer_ = 1.0f;
    stats::InstanceStats currentStats_;
    stats::WorldTelemetry currentTelemetry_;
    config::InstanceExtras currentExtras_;
    uint64_t currentDiskSizeBytes_ = 0;
    std::vector<stats::FunFact> funFacts_;
    size_t currentFactIdx_ = 0;
    float factTimer_ = 0.0f;
    std::optional<std::filesystem::path> latestLogPath_;
    std::optional<std::filesystem::path> latestCrashPath_;
    std::unordered_map<std::string, config::SyncStatus> syncStatuses_;

    // Toast notification (with optional clickable crash diagnosis!)
    std::string toastTitle_;
    std::string toastBody_;
    bool toastIsError_ = false;
    bool toastClickableCrash_ = false;
    float toastTimer_ = 0.0f;
    float toastDuration_ = 4.5f;
    std::optional<stats::CrashDiagnosis> lastCrashDiagnosis_;

    // Modal state
    ActiveModal activeModal_ = ActiveModal::None;
    ActiveModal lastFocusedModal_ = ActiveModal::None;
    float modalAnim_ = 0.0f;

    // Shared version lists
    std::vector<std::string> vanillaVersions_ = {"1.21.4", "1.21.1", "1.21", "1.20.6", "1.20.4", "1.20.1", "1.19.4", "1.18.2"};
    std::vector<std::string> neoforgeVersions_;
    bool loadingVersions_ = false;
    bool loadingNeoForge_ = false;
    std::string lastFetchedNfMc_;

    // Create Local inputs
    char localNameBuf_[128]{};
    int localLoaderIdx_ = 0;
    int selectedVanillaIdx_ = 1;
    int selectedNeoForgeIdx_ = 0;

    // Edit Instance inputs
    std::string editingInstanceId_;
    char editNameBuf_[128]{};
    char editMcVerBuf_[32]{};
    int editLoaderIdx_ = 0;
    char editLoaderVerBuf_[64]{};
    char editRamBuf_[32]{};
    char editJavaBuf_[512]{};
    char editJvmBuf_[512]{};
    char editUrlBuf_[512]{};
    char editTokenBuf_[256]{};

    // Add Network inputs
    int netUiMode_ = 0; // 0 = Easy, 1 = Advanced
    char easyNetInputBuf_[256]{};
    char netUrlBuf_[512]{};
    char netTokenBuf_[256]{};
    std::optional<sync::PackManifest> previewManifest_;
    std::string netPreviewError_;
    bool netChecking_ = false;
    std::string offlinePromptError_;

    // Import External Pack inputs
    std::vector<importer::DetectedExternalPack> detectedExternal_;
    int selectedExternalIdx_ = -1;
    bool importIncludeSaves_ = false;
    bool importIncludeUserSettings_ = true;
    bool importIncludeJvmArgs_ = true;
    bool scanningExternal_ = false;

    // Export / Built-in Easy Share inputs
    int exportUiMode_ = 0; // 0 = Easy, 1 = Advanced
    int exportMode_ = 0;
    char exportOutDirBuf_[512]{};
    char exportBaseUrlBuf_[512]{};
    char exportPackVerBuf_[64] = "1.0.0";
    bool exportDirMods_ = true;
    bool exportDirConfig_ = true;
    bool exportDirResourcePacks_ = true;
    int exportServerMinRamGb_ = 4;
    int exportServerMaxRamGb_ = 6;
    bool exportServerAikar_ = true;
    std::vector<exporter::ServerModEntry> exportServerMods_;
    net::PackShareServer shareServer_;
    std::vector<net::NetworkAdapterInfo> detectedAdapters_;
    int selectedAdapterIdx_ = 0;
    char easyShareIpBuf_[64]{};
    int easySharePort_ = 8080;
    char easyShareTokenBuf_[128]{};

    // Settings / Onboarding inputs
    char playerNameBuf_[64]{};
    char customUuidBuf_[64]{};
    char javaPathBuf_[512]{};
    char jvmArgsBuf_[512]{};
    char updateUrlBuf_[512]{};

    // Auto-update state
    std::optional<updater::UpdateManifest> pendingUpdate_;
    bool checkingUpdate_ = false;
    bool downloadingUpdate_ = false;
    float updateProgress_ = 0.0f;
    std::string updateStatusText_;

    // Bottom bar & uninstall
    char bottomNickBuf_[64]{};
    float smoothedProgress_ = 0.0f;
    bool uninstallDeleteUserData_ = false;
};

} // namespace mcl::ui
