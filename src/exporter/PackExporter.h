#pragma once

#include "config/Config.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace mcl::exporter {

struct ClientExportOptions {
    std::filesystem::path outputDir;
    std::string baseUrl;
    std::string packVersion = "1.0.0";
    std::vector<std::string> trackedDirs = {"mods", "config", "resourcepacks"};
    bool copyFiles = true;
};

struct ServerModEntry {
    std::string filename;
    std::filesystem::path fullPath;
    uint64_t sizeBytes = 0;
    bool include = true;
    bool likelyClientOnly = false;
};

struct ServerExportOptions {
    std::filesystem::path outputDir;
    int minRamGb = 4;
    int maxRamGb = 6;
    bool useAikarFlags = true;
    std::vector<ServerModEntry> mods;
};

struct ExportResult {
    bool ok = false;
    std::string error;
    size_t filesExported = 0;
    std::filesystem::path manifestPath;
    std::filesystem::path startScriptPath;
};

using ExportProgressFn = std::function<void(float progress, const std::string& statusText)>;

bool IsLikelyClientOnlyMod(const std::string& jarFilename);
std::vector<ServerModEntry> ScanInstanceModsForServer(const std::filesystem::path& instanceDir);

ExportResult ExportClientPack(const config::InstanceConfig& inst,
                              const std::filesystem::path& instanceDir,
                              const ClientExportOptions& opts,
                              ExportProgressFn progressCb = {},
                              std::stop_token st = {});

ExportResult ExportServerPack(const config::InstanceConfig& inst,
                              const std::filesystem::path& instanceDir,
                              const ServerExportOptions& opts,
                              ExportProgressFn progressCb = {},
                              std::stop_token st = {});

} // namespace mcl::exporter
