#pragma once

#include <cstdint>
#include <filesystem>
#include <stop_token>
#include <string>
#include <vector>

namespace mcl::config {

enum class LoaderType {
    Vanilla,
    NeoForge,
    Forge
};

enum class InstanceKind {
    Local,
    Network
};

enum class SyncStatus {
    Unknown,
    Ready,
    Syncing,
    Outdated,
    Error
};

std::string LoaderTypeToString(LoaderType loader);
LoaderType LoaderTypeFromString(const std::string& s);

std::string InstanceKindToString(InstanceKind kind);
InstanceKind InstanceKindFromString(const std::string& s);

struct InstanceConfig {
    std::string id;
    std::string name;
    std::string mcVersion = "1.21.1";
    LoaderType loader = LoaderType::Vanilla;
    std::string loaderVersion;
    InstanceKind kind = InstanceKind::Local;

    // Network pack fields
    std::string manifestUrl;
    std::string authToken;
    std::string packVersion;
    std::string lastSyncTime;

    // Per-instance overrides (0 / empty = use global)
    int ramMb = 0;
    std::string customJavaPath;
    std::string customJvmArgs;

    std::string LoaderBadge() const;
};

struct LauncherConfig {
    std::string playerName = "Player";
    std::string customUuid; // optional custom/TLauncher UUID (empty = offline MD5 UUID)
    std::string javaPath;
    int defaultRamMb = 4096;
    std::string defaultJvmArgs = "-XX:+UseG1GC -XX:+UnlockExperimentalVMOptions";
    std::string themeId = "obsidian_dark";
    std::string language = "ru";
    bool discordRpcEnabled = true;
    bool minimizeToTrayOnLaunch = true;
    bool offlineLanEnabled = true;
    std::string updateManifestUrl;
    std::string selectedInstanceId;
    std::vector<InstanceConfig> instances;

    const InstanceConfig* FindInstance(const std::string& id) const;
    InstanceConfig* FindInstance(const std::string& id);
    std::string GenerateUniqueInstanceId(const std::string& displayName) const;
    int EffectiveRamMb(const InstanceConfig& inst) const;
    std::string EffectiveJavaPath(const InstanceConfig& inst) const;
    std::string EffectiveJvmArgs(const InstanceConfig& inst) const;
};

bool IsValidUuidString(std::string_view s);
std::string NormalizeUuidString(std::string_view s);

LauncherConfig LoadConfig(const std::filesystem::path& path);
bool SaveConfig(const std::filesystem::path& path, const LauncherConfig& cfg);
std::string ReadPreferredLanguage();
void WritePreferredLanguage(const std::string& langCode);

struct JavaInstallInfo {
    std::string path;
    std::string label;
    int majorVersion = 0;
    int qualityTier = 2; // 3=full JDK, 2=Mojang runtime, 1=TL jvms, 0=stripped starter jre
    bool isStrippedRuntime = false;
};

struct InstanceExtras {
    size_t modCount = 0;
    size_t configCount = 0;
    size_t resourcePackCount = 0;
    size_t worldCount = 0;
};

int ParseJavaMajorFromPath(const std::string& pathOrLabel);
int RequiredJavaMajorForMc(const std::string& mcVersion);
bool IsJavaMajorCompatible(int actualMajor, int requiredMajor);
std::vector<JavaInstallInfo> DetectJavaInstallations();
std::string SelectBestJavaForInstance(const LauncherConfig& cfg,
                                      const InstanceConfig& inst,
                                      const std::vector<JavaInstallInfo>& javas);
int GetTotalSystemRamMb();

std::filesystem::path GetAppDir();
std::filesystem::path GetDefaultRootDir();
std::filesystem::path GetConfigPath(const std::filesystem::path& rootDir);
std::filesystem::path GetSharedDir(const std::filesystem::path& rootDir);
std::filesystem::path GetInstancesDir(const std::filesystem::path& rootDir);
std::filesystem::path GetInstanceDir(const std::filesystem::path& rootDir, const InstanceConfig& inst);
size_t CountInstalledMods(const std::filesystem::path& instanceDir);
InstanceExtras CountInstanceExtras(const std::filesystem::path& instanceDir);
uint64_t CalculateDirectorySizeBytes(const std::filesystem::path& dir, std::stop_token st = {});

} // namespace mcl::config
