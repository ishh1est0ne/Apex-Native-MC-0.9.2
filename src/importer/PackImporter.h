#pragma once

#include "config/Config.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace mcl::importer {

struct DetectedExternalPack {
    std::string sourceLauncher; // "TLauncher", "Prism Launcher", "Папка"
    std::string name;
    std::filesystem::path sourceDir; // Actual game dir containing mods/config/saves
    std::string mcVersion = "1.21.1";
    config::LoaderType loader = config::LoaderType::Vanilla;
    std::string loaderVersion;
    std::string jvmArgs;
    int ramMb = 0;
    size_t modCount = 0;
    bool hasConfig = false;
    bool hasResourcePacks = false;
    bool hasSaves = false;
};

struct ExternalProfileSuggestion {
    std::string launcherName; // "TLauncher", "Prism Launcher", "Minecraft Launcher"
    std::string nickname;
    std::string uuid; // normalized dashed UUID if found
};

struct ExternalJvmPreset {
    std::string sourceLabel;  // e.g. "TLauncher (общие настройки)", "Prism Launcher — MyPack"
    std::string jvmArgs;
    int ramMb = 0;
};

struct ImportResult {
    bool ok = false;
    std::string error;
    size_t filesCopied = 0;
};

using ImportProgressFn = std::function<void(float progress, const std::string& statusText)>;

std::string UnescapeJavaProperties(const std::string& raw);
std::optional<ExternalJvmPreset> ParseTLauncherProperties(const std::filesystem::path& propPath,
                                                          std::string* outNick = nullptr);
std::vector<ExternalProfileSuggestion> ParseTLauncherProfiles(const std::filesystem::path& jsonPath);
std::vector<ExternalProfileSuggestion> ParsePrismAccounts(const std::filesystem::path& jsonPath);
std::optional<ExternalJvmPreset> ParsePrismCfg(const std::filesystem::path& cfgPath,
                                               const std::string& sourceLabel);
std::vector<ExternalProfileSuggestion> ParseOfficialLauncherAccounts(const std::filesystem::path& jsonPath);
std::vector<ExternalJvmPreset> ParseOfficialLauncherProfiles(const std::filesystem::path& jsonPath);

std::vector<ExternalProfileSuggestion> DetectExternalNicknames();
std::vector<ExternalJvmPreset> DetectExternalJvmPresets();
bool HasRiskyJvmArgs(std::string_view jvmArgs);

std::vector<DetectedExternalPack> ScanExternalLaunchers();
std::optional<DetectedExternalPack> InspectExternalFolder(const std::filesystem::path& folder);

ImportResult ImportExternalPack(const DetectedExternalPack& pack,
                                const std::filesystem::path& destInstanceDir,
                                bool includeSaves,
                                bool includeUserSettings = true,
                                ImportProgressFn progressCb = {},
                                std::stop_token st = {});

} // namespace mcl::importer
