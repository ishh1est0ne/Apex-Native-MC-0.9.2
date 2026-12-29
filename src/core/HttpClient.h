#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>

namespace mcl::core::http {

struct HttpOptions {
    std::string authToken;
    int timeoutMs = 30000;
    int maxRetries = 2;
};

struct HttpResult {
    bool ok = false;
    int statusCode = 0;
    std::string body;
    std::string error;
};

using DownloadProgressFn = std::function<void(uint64_t downloaded, uint64_t total)>;

HttpResult GetString(const std::string& url,
                     const HttpOptions& options = {},
                     std::stop_token st = {});

HttpResult DownloadFile(const std::string& url,
                        const std::filesystem::path& destPath,
                        DownloadProgressFn progressCb = {},
                        const HttpOptions& options = {},
                        std::stop_token st = {});

} // namespace mcl::core::http
