#include "core/Encoding.h"
#include "i18n/I18n.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <sstream>
#include <vector>

namespace mcl::core {

std::wstring Utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return wide;
}

std::string WideToUtf8(std::wstring_view wide) {
    if (wide.empty()) return {};
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string utf8(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), needed, nullptr, nullptr);
    return utf8;
}

std::string PathToUtf8(const std::filesystem::path& path) {
    return WideToUtf8(path.wstring());
}

std::filesystem::path Utf8ToPath(std::string_view utf8) {
    return std::filesystem::path(Utf8ToWide(utf8));
}

std::string UrlEncodePath(std::string_view path) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(path.size() + 16);
    for (unsigned char c : path) {
        if (c == '\\') {
            out.push_back('/');
        } else if ((c >= 'A' && c <= 'Z') ||
                   (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') ||
                   c == '-' || c == '_' || c == '.' || c == '~' || c == '/') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
        }
    }
    return out;
}

std::string Trim(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return std::string(s.substr(start, end - start));
}

std::string ToLowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

std::string NormalizeRelPath(std::string_view relPath) {
    std::string out(relPath);
    std::replace(out.begin(), out.end(), '\\', '/');
    while (!out.empty() && out.front() == '/') {
        out.erase(out.begin());
    }
    // Collapse duplicate slashes
    std::string cleaned;
    cleaned.reserve(out.size());
    bool prevSlash = false;
    for (char c : out) {
        if (c == '/') {
            if (!prevSlash) cleaned.push_back('/');
            prevSlash = true;
        } else {
            cleaned.push_back(c);
            prevSlash = false;
        }
    }
    return cleaned;
}

std::string TruncateUtf8(std::string_view utf8, size_t maxCodePoints, std::string_view ellipsis) {
    if (maxCodePoints == 0) return std::string(ellipsis);
    size_t count = 0;
    size_t i = 0;
    while (i < utf8.size()) {
        const unsigned char b = static_cast<unsigned char>(utf8[i]);
        size_t charLen = 1;
        if ((b & 0xE0) == 0xC0) charLen = 2;
        else if ((b & 0xF0) == 0xE0) charLen = 3;
        else if ((b & 0xF8) == 0xF0) charLen = 4;

        if (i + charLen > utf8.size()) break;
        ++count;
        if (count > maxCodePoints) {
            // Re-walk to maxCodePoints - 1 (or maxCodePoints) to stay strictly within budget
            size_t cut = 0;
            size_t cp = 0;
            const size_t keep = maxCodePoints;
            while (cut < utf8.size() && cp < keep) {
                const unsigned char cb = static_cast<unsigned char>(utf8[cut]);
                size_t cl = 1;
                if ((cb & 0xE0) == 0xC0) cl = 2;
                else if ((cb & 0xF0) == 0xE0) cl = 3;
                else if ((cb & 0xF8) == 0xF0) cl = 4;
                if (cut + cl > utf8.size()) break;
                cut += cl;
                ++cp;
            }
            std::string out(utf8.substr(0, cut));
            out.append(ellipsis);
            return out;
        }
        i += charLen;
    }
    return std::string(utf8);
}

std::string SanitizeInstanceFolderName(std::string_view displayName) {
    std::wstring wide = Utf8ToWide(Trim(displayName));
    std::wstring out;
    out.reserve(wide.size());
    for (wchar_t ch : wide) {
        if (ch < 32 || ch == L'<' || ch == L'>' || ch == L':' || ch == L'"' ||
            ch == L'/' || ch == L'\\' || ch == L'|' || ch == L'?' || ch == L'*') {
            out.push_back(L'_');
        } else {
            out.push_back(ch);
        }
    }
    while (!out.empty() && (out.back() == L'.' || out.back() == L' ')) {
        out.pop_back();
    }
    if (out.empty()) {
        return "Instance";
    }
    return WideToUtf8(out);
}

bool IsSafeRelativePath(std::string_view relPath) {
    if (relPath.empty()) return false;
    if (relPath.find('\0') != std::string_view::npos) return false;
    if (relPath.front() == '/' || relPath.front() == '\\') return false;
    if (relPath.size() >= 2 && relPath[1] == ':') return false;

    std::string normalized(relPath);
    std::replace(normalized.begin(), normalized.end(), '\\', '/');

    size_t pos = 0;
    while (pos <= normalized.size()) {
        size_t next = normalized.find('/', pos);
        const std::string_view seg = (next == std::string::npos)
            ? std::string_view(normalized).substr(pos)
            : std::string_view(normalized).substr(pos, next - pos);
        if (seg == "..") {
            return false;
        }
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    return true;
}

std::filesystem::path GetExeDirectory() {
    std::vector<wchar_t> buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (len == 0) {
            return std::filesystem::current_path();
        }
        if (len < buffer.size() - 1) {
            std::filesystem::path p(std::wstring(buffer.data(), len));
            return p.parent_path();
        }
        buffer.resize(buffer.size() * 2, L'\0');
    }
}

std::string FormatUnixTime(int64_t unixSeconds) {
    const std::time_t t = static_cast<std::time_t>(unixSeconds);
    std::tm tmBuf{};
    localtime_s(&tmBuf, &t);
    std::array<char, 32> buf{};
    std::snprintf(buf.data(), buf.size(), "%04d-%02d-%02d %02d:%02d:%02d",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    return std::string(buf.data());
}

std::string FormatTimestampNow() {
    return FormatUnixTime(static_cast<int64_t>(std::time(nullptr)));
}

std::string FormatDurationRu(uint64_t seconds) {
    const uint64_t hours = seconds / 3600;
    const uint64_t mins = (seconds % 3600) / 60;
    if (hours == 0 && mins == 0) {
        return std::to_string(seconds) + " сек.";
    }
    if (hours == 0) {
        return std::to_string(mins) + " мин.";
    }
    return std::to_string(hours) + " ч. " + std::to_string(mins) + " мин.";
}

std::string FormatBytes(uint64_t bytes) {
    const bool en = i18n::IsEn();
    std::array<char, 48> buf{};
    if (bytes < 1024) {
        std::snprintf(buf.data(), buf.size(), en ? "%llu B" : "%llu Б", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ULL * 1024ULL) {
        std::snprintf(buf.data(), buf.size(), en ? "%.1f KB" : "%.1f КБ", static_cast<double>(bytes) / 1024.0);
    } else if (bytes < 1024ULL * 1024ULL * 1024ULL) {
        std::snprintf(buf.data(), buf.size(), en ? "%.1f MB" : "%.1f МБ", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else {
        std::snprintf(buf.data(), buf.size(), en ? "%.2f GB" : "%.2f ГБ", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    }
    return std::string(buf.data());
}

std::string JoinUrl(std::string_view baseUrl, std::string_view relativePath) {
    std::string base = Trim(baseUrl);
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }
    std::string rel = NormalizeRelPath(relativePath);
    if (base.empty()) return UrlEncodePath(rel);
    return base + "/" + UrlEncodePath(rel);
}

} // namespace mcl::core
