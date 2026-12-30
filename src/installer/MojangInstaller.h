#pragma once

#include "config/Config.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace mcl::installer {

struct VersionEntry {
    std::string id;
    std::string type;
    std::string url;
};

struct InstallResult {
    bool ok = false;
    std::string error;
    nlohmann::json effectiveVersionJson;
};

struct JavaEnsureResult {
    bool ok = false;
    std::string javaPath;
    std::string error;
    bool downloaded = false;
};

using ProgressFn = std::function<void(float progress, const std::string& statusText)>;

JavaEnsureResult EnsureJavaRuntime(const std::filesystem::path& sharedDir,
                                   const std::string& mcVersion,
                                   const std::string& currentJavaPath,
                                   ProgressFn progressCb = {},
                                   std::stop_token st = {});

std::vector<VersionEntry> FetchVanillaVersions(bool includeSnapshots = false,
                                               std::stop_token st = {});

std::vector<std::string> FetchNeoForgeVersions(const std::string& mcVersion,
                                               std::stop_token st = {});

bool EvaluateRulesForWindows(const nlohmann::json& rules);

std::string MavenCoordToRelativePath(const std::string& coord);

nlohmann::json MergeVersionJsons(const nlohmann::json& parent,
                                 const nlohmann::json& child);

InstallResult EnsureInstalled(const std::filesystem::path& sharedDir,
                              const config::InstanceConfig& inst,
                              const std::string& javaPath,
                              ProgressFn progressCb = {},
                              std::stop_token st = {});

InstallResult ResolveEffectiveVersionJson(const std::filesystem::path& sharedDir,
                                          const config::InstanceConfig& inst);

void SyncOfflineLanHelperMod(const std::filesystem::path& sharedDir,
                             const std::filesystem::path& instanceDir,
                             const config::InstanceConfig& inst,
                             bool enabled,
                             std::stop_token st = {});

} // namespace mcl::installer
