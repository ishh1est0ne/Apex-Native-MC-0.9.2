#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

namespace mcl::updater {

struct UpdateManifest {
    std::string version;
    std::string url;
    std::string sha256;
    uint64_t size = 0;
    std::string changelog;
    std::string releasedAt;
};

using UpdateProgressFn = std::function<void(float progress, const std::string& statusText)>;

int CompareSemVer(std::string_view a, std::string_view b);

std::optional<UpdateManifest> ParseUpdateManifestJson(const std::string& jsonText);
std::string BuildUpdateManifestJson(const UpdateManifest& manifest);

std::optional<UpdateManifest> CheckForUpdate(const std::string& manifestUrl,
                                             std::string_view currentVersion,
                                             std::stop_token st = {});

bool DownloadAndScheduleSelfUpdate(const UpdateManifest& manifest,
                                   const std::filesystem::path& currentExePath,
                                   UpdateProgressFn progressCb,
                                   std::string& outError,
                                   std::stop_token st = {});

} // namespace mcl::updater
