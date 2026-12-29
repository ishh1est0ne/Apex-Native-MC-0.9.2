#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace mcl::core {

std::wstring Utf8ToWide(std::string_view utf8);
std::string WideToUtf8(std::wstring_view wide);

std::string PathToUtf8(const std::filesystem::path& path);
std::filesystem::path Utf8ToPath(std::string_view utf8);

std::string UrlEncodePath(std::string_view path);
std::string Trim(std::string_view s);
std::string ToLowerAscii(std::string_view s);
std::string NormalizeRelPath(std::string_view relPath);
std::string TruncateUtf8(std::string_view utf8, size_t maxCodePoints, std::string_view ellipsis = "…");

std::string SanitizeInstanceFolderName(std::string_view displayName);
bool IsSafeRelativePath(std::string_view relPath);

std::filesystem::path GetExeDirectory();
std::string FormatTimestampNow();
std::string FormatUnixTime(int64_t unixSeconds);
std::string FormatDurationRu(uint64_t seconds);
std::string FormatBytes(uint64_t bytes);
std::string JoinUrl(std::string_view baseUrl, std::string_view relativePath);

} // namespace mcl::core
