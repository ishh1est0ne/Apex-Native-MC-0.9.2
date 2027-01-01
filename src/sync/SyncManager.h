#pragma once

#include "config/Config.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace mcl::sync {

struct ManifestFile {
    std::string path;
    std::string url;
    std::string sha256;
    uint64_t size = 0;
};

struct PackManifest {
    std::string name;
    std::string version = "1.0.0";
    std::string mcVersion = "1.21.1";
    config::LoaderType loader = config::LoaderType::Vanilla;
    std::string loaderVersion;
    std::string baseUrl;
    std::vector<std::string> trackedDirs = {"mods", "config", "resourcepacks"};
    std::vector<ManifestFile> files;
};

struct SyncPlan {
    std::vector<ManifestFile> toDownload;
    std::vector<std::filesystem::path> toDelete;
    size_t unchangedCount = 0;
};

struct FetchManifestResult {
    bool ok = false;
    std::string error;
    PackManifest manifest;
};

struct SyncResult {
    bool ok = false;
    std::string error;
    size_t downloadedCount = 0;
    size_t deletedCount = 0;
    size_t unchangedCount = 0;
};

using SyncProgressFn = std::function<void(float progress, const std::string& statusText)>;

bool IsProtectedPath(std::string_view relPath);
std::string NormalizeManifestUrl(const std::string& rawInput);

FetchManifestResult ParseManifestJson(const std::string& jsonText, const std::string& sourceUrl = {});
FetchManifestResult FetchManifest(const std::string& url,
                                  const std::string& authToken = {},
                                  std::stop_token st = {},
                                  int timeoutMs = 4000,
                                  int maxRetries = 2);

SyncPlan ComputeSyncPlan(const std::filesystem::path& instanceDir,
                         const PackManifest& manifest,
                         std::stop_token st = {});

SyncResult ExecuteSyncPlan(const std::filesystem::path& instanceDir,
                           const SyncPlan& plan,
                           const std::string& authToken = {},
                           SyncProgressFn progressCb = {},
                           std::stop_token st = {});

config::SyncStatus QuickCheckStatus(const std::filesystem::path& instanceDir,
                                    const std::string& manifestUrl,
                                    const std::string& authToken = {},
                                    std::stop_token st = {});

} // namespace mcl::sync
