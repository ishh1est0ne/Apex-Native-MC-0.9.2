#include "sync/SyncManager.h"
#include "core/Crypto.h"
#include "core/Encoding.h"
#include "core/HttpClient.h"
#include "core/Logger.h"
#include "i18n/I18n.h"

#include <nlohmann/json.hpp>

#include <set>

namespace mcl::sync {

namespace fs = std::filesystem;
using json = nlohmann::json;

bool IsProtectedPath(std::string_view relPath) {
    const std::string norm = core::ToLowerAscii(core::NormalizeRelPath(relPath));
    if (norm.empty()) return true;

    const auto startsWithDir = [&](std::string_view dir) {
        return norm == dir || norm.rfind(std::string(dir) + "/", 0) == 0;
    };

    if (startsWithDir("saves") ||
        startsWithDir("screenshots") ||
        startsWithDir("logs") ||
        startsWithDir("crash-reports") ||
        startsWithDir("shaderpacks") ||
        startsWithDir("journeymap") ||
        startsWithDir("xaero") ||
        startsWithDir("schematics") ||
        startsWithDir("blueprints") ||
        startsWithDir(".mixin.out") ||
        startsWithDir(".cache")) {
        return true;
    }

    if (norm == "options.txt" ||
        norm == "optionsof.txt" ||
        norm == "optionsshaders.txt" ||
        norm == "servers.dat" ||
        norm == "servers.dat_old" ||
        norm == "hotbar.nbt" ||
        norm == "command_history.txt" ||
        norm == "emi.json" ||
        norm == "ponders_watched.json" ||
        norm == "patchouli_data.json" ||
        norm == "waypointdata.dat" ||
        norm == "instance_stats.json" ||
        norm == "usercache.json" ||
        norm == "usernamecache.json" ||
        norm == "config/sodium-options.json" ||
        norm == "config/embeddium-options.json" ||
        norm == "config/iris.properties" ||
        norm == "config/oculus.properties" ||
        norm == "config/jei/bookmarks.ini" ||
        norm == "mods/_apex_offline_lan.jar") {
        return true;
    }
    return false;
}

std::string NormalizeManifestUrl(const std::string& rawInput) {
    std::string trimmed = core::Trim(rawInput);
    if (trimmed.empty()) return {};

    // Allow bare IP / host ("100.121.112.61" or "100.121.112.61:8080")
    const bool hadScheme = (trimmed.find("://") != std::string::npos);
    if (!hadScheme) {
        trimmed = "http://" + trimmed;
    }

    const size_t schemeEnd = trimmed.find("://");
    const size_t authStart = (schemeEnd == std::string::npos) ? 0 : (schemeEnd + 3);
    const size_t pathStart = trimmed.find('/', authStart);
    const std::string hostPort = (pathStart == std::string::npos)
        ? trimmed.substr(authStart)
        : trimmed.substr(authStart, pathStart - authStart);

    const bool hasJson = (core::ToLowerAscii(trimmed).find(".json") != std::string::npos);
    const bool isHttp = (core::ToLowerAscii(trimmed.substr(0, 7)) == "http://");
    const bool looksLikePrivateIp =
        hostPort.rfind("100.", 0) == 0 ||
        hostPort.rfind("192.168.", 0) == 0 ||
        hostPort.rfind("10.", 0) == 0 ||
        hostPort.rfind("172.", 0) == 0 ||
        hostPort.rfind("26.", 0) == 0 ||
        hostPort.rfind("127.", 0) == 0;

    // Default to :8080 for bare host inputs or private/Tailscale IP URLs without explicit .json path
    if (!hostPort.empty() && hostPort.find(':') == std::string::npos && isHttp &&
        (!hadScheme || (!hasJson && looksLikePrivateIp))) {
        const size_t insertPos = authStart + hostPort.size();
        trimmed.insert(insertPos, ":8080");
    }

    if (!hasJson) {
        while (!trimmed.empty() && trimmed.back() == '/') trimmed.pop_back();
        const size_t slashAfterHost = trimmed.find('/', authStart);
        if (slashAfterHost == std::string::npos) {
            trimmed += "/pack/manifest.json";
        } else {
            trimmed += "/manifest.json";
        }
    }
    return trimmed;
}

namespace {

std::string DeriveBaseUrlFromManifestUrl(const std::string& manifestUrl) {
    const auto slash = manifestUrl.rfind('/');
    if (slash == std::string::npos || slash <= 8) return {};
    return manifestUrl.substr(0, slash);
}

bool IsInsideTrackedDir(const std::string& normRel, const std::vector<std::string>& trackedDirs) {
    const std::string lowerRel = core::ToLowerAscii(normRel);
    for (const auto& dir : trackedDirs) {
        const std::string lowerDir = core::ToLowerAscii(core::NormalizeRelPath(dir));
        if (lowerDir.empty()) continue;
        if (lowerRel.rfind(lowerDir + "/", 0) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

FetchManifestResult ParseManifestJson(const std::string& jsonText, const std::string& sourceUrl) {
    FetchManifestResult res;
    try {
        const json j = json::parse(jsonText);
        if (!j.is_object()) {
            res.error = i18n::Tr("Манифест должен быть JSON-объектом", "Manifest must be a JSON object");
            return res;
        }

        PackManifest m;
        m.name = j.value("name", "");
        m.version = j.value("version", "1.0.0");
        m.mcVersion = j.value("mc_version", j.value("minecraft_version", "1.21.1"));
        m.loader = config::LoaderTypeFromString(j.value("loader", "vanilla"));
        m.loaderVersion = j.value("loader_version", "");
        m.baseUrl = j.value("base_url", "");
        if (m.baseUrl.empty() && !sourceUrl.empty()) {
            m.baseUrl = DeriveBaseUrlFromManifestUrl(sourceUrl);
        }

        if (m.name.empty()) {
            res.error = i18n::Tr("В манифесте отсутствует поле 'name'", "Manifest is missing required 'name' field");
            return res;
        }

        if (j.contains("tracked_dirs") && j["tracked_dirs"].is_array()) {
            m.trackedDirs.clear();
            for (const auto& d : j["tracked_dirs"]) {
                if (!d.is_string()) continue;
                const std::string nd = core::NormalizeRelPath(d.get<std::string>());
                if (!nd.empty() && core::IsSafeRelativePath(nd) && !IsProtectedPath(nd)) {
                    m.trackedDirs.push_back(nd);
                }
            }
            if (m.trackedDirs.empty()) {
                m.trackedDirs = {"mods", "config", "resourcepacks"};
            }
        }

        if (j.contains("files") && j["files"].is_array()) {
            for (const auto& f : j["files"]) {
                if (!f.is_object()) continue;
                ManifestFile mf;
                mf.path = core::NormalizeRelPath(f.value("path", ""));
                if (mf.path.empty() || !core::IsSafeRelativePath(mf.path)) {
                    res.error = std::string(i18n::Tr("Небезопасный путь в манифесте: ", "Unsafe path in manifest: ")) + f.value("path", "");
                    return res;
                }
                if (IsProtectedPath(mf.path)) {
                    // Never allow remote manifest to overwrite protected user data
                    continue;
                }
                mf.url = f.value("url", "");
                if (mf.url.empty() && !m.baseUrl.empty()) {
                    mf.url = core::JoinUrl(m.baseUrl, mf.path);
                }
                mf.sha256 = core::ToLowerAscii(f.value("sha256", ""));
                mf.size = f.value("size", uint64_t{0});
                if (!mf.url.empty()) {
                    m.files.push_back(std::move(mf));
                }
            }
        }

        res.ok = true;
        res.manifest = std::move(m);
    } catch (const std::exception& e) {
        res.error = std::string(i18n::Tr("Ошибка разбора manifest.json: ", "Failed to parse manifest.json: ")) + e.what();
    }
    return res;
}

FetchManifestResult FetchManifest(const std::string& url,
                                  const std::string& authToken,
                                  std::stop_token st,
                                  int timeoutMs,
                                  int maxRetries) {
    FetchManifestResult res;
    std::string trimmed = NormalizeManifestUrl(url);
    if (trimmed.empty()) {
        res.error = i18n::Tr("URL манифеста пуст", "Manifest URL is empty");
        return res;
    }

    core::log::Info("Sync", "Fetching manifest: " + trimmed + " (timeout=" + std::to_string(timeoutMs) + "ms, retries=" + std::to_string(maxRetries) + ")");
    core::http::HttpOptions opts;
    opts.authToken = authToken;
    opts.timeoutMs = std::max(1000, timeoutMs);
    opts.maxRetries = std::max(0, maxRetries);
    auto httpRes = core::http::GetString(trimmed, opts, st);
    // Convenience fallback: if /pack/manifest.json returned 404, also try /manifest.json
    if (!httpRes.ok && httpRes.statusCode == 404) {
        const std::string suffix = "/pack/manifest.json";
        if (trimmed.size() > suffix.size() &&
            core::ToLowerAscii(trimmed.substr(trimmed.size() - suffix.size())) == suffix) {
            const std::string altUrl = trimmed.substr(0, trimmed.size() - suffix.size()) + "/manifest.json";
            core::log::Warn("Sync", "404 on /pack/manifest.json, trying fallback: " + altUrl);
            const auto altRes = core::http::GetString(altUrl, opts, st);
            if (altRes.ok) {
                trimmed = altUrl;
                httpRes = altRes;
            }
        }
    }
    if (!httpRes.ok) {
        core::log::Warn("Sync", "Manifest fetch failed (" + trimmed + "): " + httpRes.error);
        res.error = httpRes.error;
        return res;
    }
    auto parsed = ParseManifestJson(httpRes.body, trimmed);
    if (parsed.ok) {
        core::log::Info("Sync", "Manifest ok: " + parsed.manifest.name + " v" + parsed.manifest.version +
                                    " (" + std::to_string(parsed.manifest.files.size()) + " files)");
    } else {
        core::log::Error("Sync", "Manifest parse error: " + parsed.error);
    }
    return parsed;
}

SyncPlan ComputeSyncPlan(const fs::path& instanceDir,
                         const PackManifest& manifest,
                         std::stop_token st) {
    SyncPlan plan;
    std::set<std::string> expectedLower;

    for (const auto& mf : manifest.files) {
        if (st.stop_requested()) break;
        const std::string norm = core::NormalizeRelPath(mf.path);
        if (!core::IsSafeRelativePath(norm) || IsProtectedPath(norm)) {
            continue;
        }
        expectedLower.insert(core::ToLowerAscii(norm));

        const fs::path localPath = instanceDir / core::Utf8ToPath(norm);
        std::error_code ec;
        if (!fs::is_regular_file(localPath, ec)) {
            plan.toDownload.push_back(mf);
            continue;
        }

        if (!mf.sha256.empty()) {
            const std::string actual = core::crypto::Sha256File(localPath, st);
            if (actual.empty() || core::ToLowerAscii(actual) != core::ToLowerAscii(mf.sha256)) {
                plan.toDownload.push_back(mf);
                continue;
            }
        } else if (mf.size > 0) {
            const uint64_t actualSize = fs::file_size(localPath, ec);
            if (ec || actualSize != mf.size) {
                plan.toDownload.push_back(mf);
                continue;
            }
        }

        ++plan.unchangedCount;
    }

    // Detect stale extra files strictly inside trackedDirs
    std::error_code ec;
    for (const auto& dirName : manifest.trackedDirs) {
        if (st.stop_requested()) break;
        const std::string normDir = core::NormalizeRelPath(dirName);
        if (!core::IsSafeRelativePath(normDir) || IsProtectedPath(normDir)) continue;

        const fs::path dirPath = instanceDir / core::Utf8ToPath(normDir);
        if (!fs::is_directory(dirPath, ec)) continue;

        for (const auto& entry : fs::recursive_directory_iterator(dirPath, ec)) {
            if (st.stop_requested()) break;
            if (!entry.is_regular_file(ec)) continue;
            const fs::path relFs = fs::relative(entry.path(), instanceDir, ec);
            if (ec) continue;
            const std::string relNorm = core::NormalizeRelPath(core::PathToUtf8(relFs));
            if (IsProtectedPath(relNorm)) continue;
            if (!IsInsideTrackedDir(relNorm, manifest.trackedDirs)) continue;

            if (!expectedLower.contains(core::ToLowerAscii(relNorm))) {
                plan.toDelete.push_back(entry.path());
            }
        }
    }

    return plan;
}

SyncResult ExecuteSyncPlan(const fs::path& instanceDir,
                           const SyncPlan& plan,
                           const std::string& authToken,
                           SyncProgressFn progressCb,
                           std::stop_token st) {
    SyncResult res;
    res.unchangedCount = plan.unchangedCount;

    const size_t totalOps = plan.toDownload.size() + plan.toDelete.size();
    if (totalOps == 0) {
        res.ok = true;
        if (progressCb) progressCb(1.0f, i18n::Tr("Файлы сборки актуальны", "Modpack files are up to date"));
        return res;
    }

    core::http::HttpOptions opts;
    opts.authToken = authToken;
    size_t completed = 0;

    for (const auto& mf : plan.toDownload) {
        if (st.stop_requested()) {
            res.error = i18n::Tr("Синхронизация отменена", "Sync canceled");
            return res;
        }
        const std::string norm = core::NormalizeRelPath(mf.path);
        if (!core::IsSafeRelativePath(norm) || IsProtectedPath(norm)) {
            continue;
        }

        const fs::path dest = instanceDir / core::Utf8ToPath(norm);
        if (progressCb) {
            progressCb(static_cast<float>(completed) / static_cast<float>(totalOps),
                       std::string(i18n::Tr("Скачивание: ", "Downloading: ")) + norm);
        }

        const auto dl = core::http::DownloadFile(mf.url, dest, {}, opts, st);
        if (!dl.ok) {
            res.error = std::string(i18n::Tr("Не удалось скачать ", "Failed to download ")) + norm + ": " + dl.error;
            return res;
        }

        if (!mf.sha256.empty()) {
            const std::string actual = core::crypto::Sha256File(dest, st);
            if (core::ToLowerAscii(actual) != core::ToLowerAscii(mf.sha256)) {
                std::error_code ec;
                fs::remove(dest, ec);
                res.error = std::string(i18n::Tr("SHA-256 не совпал после загрузки: ", "SHA-256 mismatch after download: ")) + norm;
                return res;
            }
        }

        ++res.downloadedCount;
        ++completed;
    }

    for (const auto& stalePath : plan.toDelete) {
        if (st.stop_requested()) {
            res.error = i18n::Tr("Синхронизация отменена", "Sync canceled");
            return res;
        }
        std::error_code ec;
        const fs::path relFs = fs::relative(stalePath, instanceDir, ec);
        if (!ec) {
            const std::string relNorm = core::NormalizeRelPath(core::PathToUtf8(relFs));
            if (IsProtectedPath(relNorm)) continue;
        }
        if (fs::remove(stalePath, ec)) {
            ++res.deletedCount;
        }
        ++completed;
        if (progressCb) {
            progressCb(static_cast<float>(completed) / static_cast<float>(totalOps),
                       i18n::Tr("Удаление устаревших файлов...", "Removing outdated files..."));
        }
    }

    res.ok = true;
    if (progressCb) progressCb(1.0f, i18n::Tr("Синхронизация завершена", "Sync complete"));
    return res;
}

config::SyncStatus QuickCheckStatus(const fs::path& instanceDir,
                                    const std::string& manifestUrl,
                                    const std::string& authToken,
                                    std::stop_token st) {
    const auto fetched = FetchManifest(manifestUrl, authToken, st);
    if (!fetched.ok) {
        return config::SyncStatus::Error;
    }
    const auto plan = ComputeSyncPlan(instanceDir, fetched.manifest, st);
    if (st.stop_requested()) return config::SyncStatus::Unknown;
    return (plan.toDownload.empty() && plan.toDelete.empty())
        ? config::SyncStatus::Ready
        : config::SyncStatus::Outdated;
}

} // namespace mcl::sync
