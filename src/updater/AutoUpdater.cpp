#include "updater/AutoUpdater.h"
#include "core/Crypto.h"
#include "core/Encoding.h"
#include "core/HttpClient.h"
#include "core/WinHandles.h"
#include "i18n/I18n.h"

#include <nlohmann/json.hpp>

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <vector>

namespace mcl::updater {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::vector<int> ParseVersionParts(std::string_view v) {
    std::vector<int> parts;
    size_t i = 0;
    while (i < v.size() && (v[i] == 'v' || v[i] == 'V' || v[i] == ' ')) ++i;
    while (i < v.size()) {
        if (std::isdigit(static_cast<unsigned char>(v[i]))) {
            int num = 0;
            while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]))) {
                num = num * 10 + (v[i] - '0');
                ++i;
            }
            parts.push_back(num);
        } else if (v[i] == '.') {
            ++i;
        } else {
            break;
        }
    }
    if (parts.empty()) parts.push_back(0);
    return parts;
}

} // namespace

int CompareSemVer(std::string_view a, std::string_view b) {
    auto splitPre = [](std::string_view v) -> std::pair<std::string_view, bool> {
        const size_t dash = v.find('-');
        if (dash == std::string_view::npos) return {v, false};
        return {v.substr(0, dash), true};
    };
    const auto [baseA, preA] = splitPre(a);
    const auto [baseB, preB] = splitPre(b);
    const auto pa = ParseVersionParts(baseA);
    const auto pb = ParseVersionParts(baseB);
    const size_t n = std::max(pa.size(), pb.size());
    for (size_t i = 0; i < n; ++i) {
        const int va = i < pa.size() ? pa[i] : 0;
        const int vb = i < pb.size() ? pb[i] : 0;
        if (va < vb) return -1;
        if (va > vb) return 1;
    }
    if (preA != preB) return preA ? -1 : 1; // e.g., 0.7.1-pre < 0.7.1
    if (preA && preB) {
        const std::string_view tagA = a.substr(a.find('-') + 1);
        const std::string_view tagB = b.substr(b.find('-') + 1);
        if (tagA < tagB) return -1;
        if (tagA > tagB) return 1;
    }
    return 0;
}

std::optional<UpdateManifest> ParseUpdateManifestJson(const std::string& jsonText) {
    try {
        const json j = json::parse(jsonText);
        if (!j.is_object()) return std::nullopt;
        UpdateManifest m;
        m.version = j.value("version", "");
        m.url = j.value("url", "");
        m.sha256 = core::ToLowerAscii(j.value("sha256", ""));
        m.size = j.value("size", uint64_t{0});
        m.changelog = j.value("changelog", "");
        m.releasedAt = j.value("released_at", "");
        if (m.version.empty() || m.url.empty()) return std::nullopt;
        return m;
    } catch (...) {
        return std::nullopt;
    }
}

std::string BuildUpdateManifestJson(const UpdateManifest& manifest) {
    json j{
        {"version", manifest.version},
        {"url", manifest.url},
        {"sha256", core::ToLowerAscii(manifest.sha256)},
        {"size", manifest.size},
        {"changelog", manifest.changelog},
        {"released_at", manifest.releasedAt.empty() ? core::FormatTimestampNow() : manifest.releasedAt}
    };
    return j.dump(2) + "\n";
}

std::optional<UpdateManifest> CheckForUpdate(const std::string& manifestUrl,
                                             std::string_view currentVersion,
                                             std::stop_token st) {
    const std::string trimmed = core::Trim(manifestUrl);
    if (trimmed.empty()) return std::nullopt;

    const auto res = core::http::GetString(trimmed, {{}, 12000, 1}, st);
    if (!res.ok) return std::nullopt;

    auto parsed = ParseUpdateManifestJson(res.body);
    if (!parsed.has_value()) return std::nullopt;

    if (CompareSemVer(parsed->version, currentVersion) > 0) {
        return parsed;
    }
    return std::nullopt;
}

bool DownloadAndScheduleSelfUpdate(const UpdateManifest& manifest,
                                   const fs::path& currentExePath,
                                   UpdateProgressFn progressCb,
                                   std::string& outError,
                                   std::stop_token st) {
    fs::path newExePath = currentExePath;
    newExePath += L".new";

    if (progressCb) progressCb(0.05f, std::string(i18n::Tr("Загрузка обновления ", "Downloading update ")) + manifest.version + "...");
    const auto dl = core::http::DownloadFile(
        manifest.url, newExePath,
        [&](uint64_t got, uint64_t total) {
            if (progressCb) {
                const float frac = total > 0 ? static_cast<float>(got) / static_cast<float>(total) : 0.5f;
                progressCb(0.05f + frac * 0.85f, std::string(i18n::Tr("Загрузка обновления: ", "Downloading update: ")) + core::FormatBytes(got));
            }
        },
        {{}, 30000, 2}, st);

    if (!dl.ok) {
        outError = dl.error;
        return false;
    }

    if (!manifest.sha256.empty()) {
        if (progressCb) progressCb(0.93f, i18n::Tr("Проверка контрольной суммы...", "Verifying checksum..."));
        const std::string actual = core::crypto::Sha256File(newExePath, st);
        if (core::ToLowerAscii(actual) != core::ToLowerAscii(manifest.sha256)) {
            std::error_code ec;
            fs::remove(newExePath, ec);
            outError = i18n::Tr("Контрольная сумма SHA-256 не совпала — обновление отменено.", "SHA-256 checksum mismatch — update canceled.");
            return false;
        }
    }

    const fs::path batPath = fs::temp_directory_path() / L"apex_apply_update.bat";
    const DWORD pid = GetCurrentProcessId();
    const std::wstring targetW = currentExePath.wstring();
    const std::wstring newW = newExePath.wstring();

    std::string bat;
    bat += "@echo off\r\n";
    bat += "chcp 65001 >nul\r\n";
    bat += "set \"PID=" + std::to_string(pid) + "\"\r\n";
    bat += "set \"NEW=" + core::WideToUtf8(newW) + "\"\r\n";
    bat += "set \"DST=" + core::WideToUtf8(targetW) + "\"\r\n";
    bat += ":waitloop\r\n";
    bat += "tasklist /FI \"PID eq %PID%\" 2>nul | find \"%PID%\" >nul\r\n";
    bat += "if not errorlevel 1 (\r\n";
    bat += "  ping -n 2 127.0.0.1 >nul\r\n";
    bat += "  goto waitloop\r\n";
    bat += ")\r\n";
    bat += "move /Y \"%NEW%\" \"%DST%\" >nul\r\n";
    bat += "start \"\" \"%DST%\"\r\n";
    bat += "del \"%~f0\" >nul 2>&1\r\n";

    {
        std::ofstream bf(batPath, std::ios::binary | std::ios::trunc);
        if (!bf.is_open()) {
            outError = i18n::Tr("Не удалось создать скрипт обновления.", "Failed to create update script.");
            return false;
        }
        bf.write(bat.data(), static_cast<std::streamsize>(bat.size()));
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"cmd.exe /c \"" + batPath.wstring() + L"\"";
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
        outError = i18n::Tr("Не удалось запустить скрипт обновления.", "Failed to launch update script.");
        return false;
    }
    core::ScopedHandle hp(pi.hProcess);
    core::ScopedHandle ht(pi.hThread);

    if (progressCb) progressCb(1.0f, i18n::Tr("Перезапуск...", "Restarting..."));
    return true;
}

} // namespace mcl::updater
