#include "installer/MojangInstaller.h"
#include "core/Crypto.h"
#include "core/Encoding.h"
#include "core/HttpClient.h"
#include "core/Logger.h"
#include "core/WinHandles.h"
#include "i18n/I18n.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

namespace mcl::installer {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr const char* kMojangManifestUrl =
    "https://launchermeta.mojang.com/mc/game/version_manifest_v2.json";
constexpr const char* kNeoForgeMavenVersionsUrl =
    "https://maven.neoforged.net/api/maven/versions/releases/net/neoforged/neoforge";
constexpr const char* kNeoForgeMavenBase =
    "https://maven.neoforged.net/releases/net/neoforged/neoforge";
constexpr const char* kMojangAssetsBase =
    "https://resources.download.minecraft.net";
constexpr const char* kOfflineLanModUrl =
    "https://cdn.modrinth.com/data/SqnBX2qd/versions/C1Wg17Qf/lanserverproperties-1.13.2-neoforge.jar";
constexpr const char* kOfflineLanModSha1 =
    "96fa378bcfb822f753366fded4991f1eeba78e21";
constexpr const char* kOfflineLanCacheFile =
    "lanserverproperties-1.13.2-neoforge.jar";
constexpr const char* kOfflineLanInstanceFile =
    "_apex_offline_lan.jar";

std::string ExtractVersionKey(const json& lib) {
    if (!lib.contains("name") || !lib["name"].is_string()) return {};
    const std::string name = lib["name"].get<std::string>();
    // group:artifact:version[:classifier][@ext]
    std::vector<std::string> parts;
    std::stringstream ss(name);
    std::string item;
    while (std::getline(ss, item, ':')) {
        parts.push_back(item);
    }
    if (parts.size() < 3) return name;
    std::string key = parts[0] + ":" + parts[1];
    if (parts.size() >= 4) {
        std::string cls = parts[3];
        const auto at = cls.find('@');
        if (at != std::string::npos) cls = cls.substr(0, at);
        key += ":" + cls;
    }
    return key;
}

bool CheckFileSha1(const fs::path& path, const std::string& expectedSha1, std::stop_token st) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return false;
    if (expectedSha1.empty()) return true;
    const std::string actual = core::crypto::Sha1File(path, st);
    return !actual.empty() && core::ToLowerAscii(actual) == core::ToLowerAscii(expectedSha1);
}

bool DownloadWithSha1(const std::string& url,
                      const fs::path& dest,
                      const std::string& expectedSha1,
                      std::stop_token st,
                      std::string& outError) {
    if (CheckFileSha1(dest, expectedSha1, st)) {
        return true;
    }
    auto res = core::http::DownloadFile(url, dest, {}, {}, st);
    if (!res.ok) {
        outError = res.error;
        return false;
    }
    if (!expectedSha1.empty() && !CheckFileSha1(dest, expectedSha1, st)) {
        std::error_code ec;
        fs::remove(dest, ec);
        outError = std::string(i18n::Tr("Не совпал SHA-1 для файла: ", "SHA-1 mismatch for file: ")) + core::PathToUtf8(dest.filename());
        return false;
    }
    return true;
}

bool RunProcessCapture(const std::wstring& cmdLine,
                       const fs::path& workDir,
                       const std::function<void(const std::string&)>& onLine,
                       std::stop_token st,
                       DWORD& outExitCode,
                       std::string& outError) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE readRaw = nullptr;
    HANDLE writeRaw = nullptr;
    if (!CreatePipe(&readRaw, &writeRaw, &sa, 0)) {
        outError = i18n::Tr("Не удалось создать канал stdout", "Failed to create stdout pipe");
        return false;
    }
    core::ScopedHandle readPipe(readRaw);
    core::ScopedHandle writePipe(writeRaw);
    SetHandleInformation(readPipe.get(), HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writePipe.get();
    si.hStdError = writePipe.get();
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmdLine;
    const std::wstring workDirW = workDir.wstring();
    const BOOL ok = CreateProcessW(
        nullptr,
        mutableCmd.data(),
        nullptr, nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        workDirW.empty() ? nullptr : workDirW.c_str(),
        &si,
        &pi);
    writePipe.reset();

    if (!ok) {
        outError = std::string(i18n::Tr("Не удалось запустить процесс (код ошибки Windows: ", "Failed to launch process (Windows error code: ")) + std::to_string(GetLastError()) + ")";
        return false;
    }

    core::ScopedHandle hProcess(pi.hProcess);
    core::ScopedHandle hThread(pi.hThread);

    std::string pending;
    char buf[1024];
    for (;;) {
        if (st.stop_requested()) {
            TerminateProcess(hProcess.get(), 1);
            WaitForSingleObject(hProcess.get(), 2000);
            outError = i18n::Tr("Установка отменена", "Installation canceled");
            return false;
        }

        DWORD avail = 0;
        if (PeekNamedPipe(readPipe.get(), nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD bytesRead = 0;
            const DWORD toRead = std::min<DWORD>(avail, sizeof(buf));
            if (ReadFile(readPipe.get(), buf, toRead, &bytesRead, nullptr) && bytesRead > 0) {
                pending.append(buf, bytesRead);
                size_t nl = 0;
                while ((nl = pending.find('\n')) != std::string::npos) {
                    std::string line = core::Trim(pending.substr(0, nl));
                    pending.erase(0, nl + 1);
                    if (!line.empty() && onLine) {
                        onLine(line);
                    }
                }
            }
        }

        const DWORD waitRes = WaitForSingleObject(hProcess.get(), 100);
        if (waitRes == WAIT_OBJECT_0) {
            // Drain remaining output
            DWORD bytesRead = 0;
            while (ReadFile(readPipe.get(), buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0) {
                pending.append(buf, bytesRead);
            }
            if (!pending.empty() && onLine) {
                std::string last = core::Trim(pending);
                if (!last.empty()) onLine(last);
            }
            break;
        }
    }

    GetExitCodeProcess(hProcess.get(), &outExitCode);
    return true;
}

bool ExtractJarToDir(const fs::path& jarPath, const fs::path& destDir, std::stop_token st) {
    std::error_code ec;
    fs::create_directories(destDir, ec);
    const std::wstring cmd = L"tar.exe -xf \"" + jarPath.wstring() + L"\" -C \"" + destDir.wstring() + L"\"";
    DWORD exitCode = 1;
    std::string err;
    if (!RunProcessCapture(cmd, destDir, nullptr, st, exitCode, err) || exitCode != 0) {
        core::log::Warn("Installer", "tar.exe failed for " + core::PathToUtf8(jarPath.filename()) +
                                         " (code " + std::to_string(exitCode) + "), trying PowerShell Expand-Archive");
        exitCode = 1;
        err.clear();
        const std::wstring psCmd =
            L"powershell.exe -NoProfile -NonInteractive -Command \"Expand-Archive -LiteralPath '" +
            jarPath.wstring() + L"' -DestinationPath '" + destDir.wstring() + L"' -Force\"";
        if (!RunProcessCapture(psCmd, destDir, nullptr, st, exitCode, err) || exitCode != 0) {
            core::log::Error("Installer", "ExtractJarToDir failed for " + core::PathToUtf8(jarPath.filename()) +
                                              " (code " + std::to_string(exitCode) + "): " + err);
            return false;
        }
    }
    fs::remove_all(destDir / "META-INF", ec);
    return true;
}

bool CompareNeoForgeVersionDesc(const std::string& a, const std::string& b) {
    auto splitNums = [](const std::string& v) {
        std::vector<int> nums;
        size_t i = 0;
        while (i < v.size()) {
            if (std::isdigit(static_cast<unsigned char>(v[i]))) {
                int val = 0;
                while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]))) {
                    val = val * 10 + (v[i] - '0');
                    ++i;
                }
                nums.push_back(val);
            } else {
                ++i;
            }
        }
        return nums;
    };
    const auto na = splitNums(a);
    const auto nb = splitNums(b);
    const size_t n = std::max(na.size(), nb.size());
    for (size_t i = 0; i < n; ++i) {
        const int va = i < na.size() ? na[i] : 0;
        const int vb = i < nb.size() ? nb[i] : 0;
        if (va != vb) return va > vb;
    }
    const bool aBeta = a.find("beta") != std::string::npos;
    const bool bBeta = b.find("beta") != std::string::npos;
    if (aBeta != bBeta) return !aBeta;
    return a > b;
}

std::string NeoForgePrefixForMc(const std::string& mcVersion) {
    // 1.21.1 -> 21.1., 1.21 -> 21.0., 1.20.4 -> 20.4.
    std::vector<std::string> parts;
    std::stringstream ss(mcVersion);
    std::string item;
    while (std::getline(ss, item, '.')) {
        parts.push_back(item);
    }
    if (parts.size() < 2 || parts[0] != "1") return {};
    const std::string minor = parts[1];
    const std::string patch = parts.size() >= 3 ? parts[2] : "0";
    return minor + "." + patch + ".";
}

struct DownloadTask {
    std::string url;
    fs::path dest;
    std::string sha1;
};

bool RunParallelDownloads(const std::vector<DownloadTask>& tasks,
                          size_t maxThreads,
                          const std::function<void(size_t done, size_t total)>& onProgress,
                          std::stop_token st,
                          std::string& outError) {
    if (tasks.empty()) return true;

    std::atomic<size_t> doneCount{0};
    const size_t totalTasks = tasks.size();

    auto runPass = [&](const std::vector<DownloadTask>& passTasks,
                       size_t threads,
                       std::vector<DownloadTask>& outFailed,
                       std::string& outFirstError) {
        std::atomic<size_t> nextIdx{0};
        std::mutex failMutex;
        outFailed.clear();
        outFirstError.clear();

        const size_t workerCount = std::min(std::max<size_t>(1, threads), passTasks.size());
        std::vector<std::jthread> workers;
        workers.reserve(workerCount);

        for (size_t w = 0; w < workerCount; ++w) {
            workers.emplace_back([&]() {
                for (;;) {
                    if (st.stop_requested()) return;
                    const size_t idx = nextIdx.fetch_add(1, std::memory_order_relaxed);
                    if (idx >= passTasks.size()) return;

                    std::string localErr;
                    if (!DownloadWithSha1(passTasks[idx].url, passTasks[idx].dest, passTasks[idx].sha1, st, localErr)) {
                        if (st.stop_requested()) return;
                        std::lock_guard lock(failMutex);
                        if (outFirstError.empty()) {
                            outFirstError = localErr;
                        }
                        outFailed.push_back(passTasks[idx]);
                        continue;
                    }
                    const size_t done = doneCount.fetch_add(1, std::memory_order_relaxed) + 1;
                    if (onProgress) {
                        onProgress(done, totalTasks);
                    }
                }
            });
        }
        workers.clear(); // joins all jthreads
    };

    std::vector<DownloadTask> failedTasks;
    std::string firstError;
    runPass(tasks, maxThreads, failedTasks, firstError);

    if (st.stop_requested()) {
        outError = i18n::Tr("Загрузка отменена", "Download canceled");
        return false;
    }

    // Second-pass retry for transient failures (e.g., 12030 / dropped keep-alive on large asset batches)
    if (!failedTasks.empty()) {
        for (int ms = 0; ms < 1500; ms += 50) {
            if (st.stop_requested()) {
                outError = i18n::Tr("Загрузка отменена", "Download canceled");
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }

        const std::vector<DownloadTask> retryTasks = std::move(failedTasks);
        failedTasks.clear();
        firstError.clear();
        runPass(retryTasks, 2, failedTasks, firstError);

        if (st.stop_requested()) {
            outError = i18n::Tr("Загрузка отменена", "Download canceled");
            return false;
        }
    }

    if (!failedTasks.empty()) {
        outError = !firstError.empty()
                       ? firstError
                       : i18n::Tr("Не удалось загрузить часть файлов", "Failed to download some files");
        return false;
    }
    return true;
}

bool EnsureLibrariesAndNatives(const fs::path& sharedDir,
                               const json& versionJson,
                               const std::string& nativesVersionId,
                               const ProgressFn& progressCb,
                               float progressStart,
                               float progressSpan,
                               std::stop_token st,
                               std::string& outError) {
    if (!versionJson.contains("libraries") || !versionJson["libraries"].is_array()) {
        return true;
    }

    const fs::path libsDir = sharedDir / "libraries";
    const fs::path nativesDir = sharedDir / "natives" / core::Utf8ToPath(nativesVersionId);

    std::vector<DownloadTask> tasks;
    std::vector<fs::path> nativeJars;

    for (const auto& lib : versionJson["libraries"]) {
        if (lib.contains("rules") && !EvaluateRulesForWindows(lib["rules"])) {
            continue;
        }
        if (lib.contains("downloads") && lib["downloads"].is_object()) {
            const auto& dl = lib["downloads"];
            if (dl.contains("artifact") && dl["artifact"].is_object()) {
                const auto& art = dl["artifact"];
                const std::string relPath = art.value("path", "");
                const std::string url = art.value("url", "");
                const std::string sha1 = art.value("sha1", "");
                if (!relPath.empty() && !url.empty() && core::IsSafeRelativePath(relPath)) {
                    const fs::path dest = libsDir / core::Utf8ToPath(relPath);
                    if (!CheckFileSha1(dest, sha1, st)) {
                        tasks.push_back({url, dest, sha1});
                    }
                }
            }
            if (lib.contains("natives") && lib["natives"].contains("windows") &&
                dl.contains("classifiers") && dl["classifiers"].is_object()) {
                std::string nativeKey = lib["natives"]["windows"].get<std::string>();
                const auto pos = nativeKey.find("${arch}");
                if (pos != std::string::npos) {
                    nativeKey.replace(pos, 7, "64");
                }
                if (dl["classifiers"].contains(nativeKey)) {
                    const auto& cls = dl["classifiers"][nativeKey];
                    const std::string relPath = cls.value("path", "");
                    const std::string url = cls.value("url", "");
                    const std::string sha1 = cls.value("sha1", "");
                    if (!relPath.empty() && !url.empty() && core::IsSafeRelativePath(relPath)) {
                        const fs::path dest = libsDir / core::Utf8ToPath(relPath);
                        if (!CheckFileSha1(dest, sha1, st)) {
                            tasks.push_back({url, dest, sha1});
                        }
                        nativeJars.push_back(dest);
                    }
                }
            }
        } else if (lib.contains("name") && lib["name"].is_string()) {
            const std::string relPath = MavenCoordToRelativePath(lib["name"].get<std::string>());
            if (!relPath.empty() && core::IsSafeRelativePath(relPath)) {
                const fs::path dest = libsDir / core::Utf8ToPath(relPath);
                std::error_code ec;
                if (!fs::is_regular_file(dest, ec)) {
                    std::string baseUrl = lib.value("url", "https://libraries.minecraft.net/");
                    tasks.push_back({core::JoinUrl(baseUrl, relPath), dest, ""});
                }
            }
        }
    }

    if (!tasks.empty()) {
        const bool ok = RunParallelDownloads(
            tasks, 6,
            [&](size_t done, size_t total) {
                if (progressCb) {
                    const float p = progressStart + progressSpan * (static_cast<float>(done) / static_cast<float>(total));
                    progressCb(p, std::string(i18n::Tr("Загрузка библиотек: ", "Downloading libraries: ")) + std::to_string(done) + " / " + std::to_string(total));
                }
            },
            st, outError);
        if (!ok) return false;
    }

    for (const auto& jar : nativeJars) {
        if (!ExtractJarToDir(jar, nativesDir, st)) {
            outError = std::string(i18n::Tr("Не удалось распаковать нативную библиотеку: ", "Failed to extract native library: ")) + core::PathToUtf8(jar.filename());
            return false;
        }
    }
    return true;
}

bool EnsureVanillaInstalled(const fs::path& sharedDir,
                            const std::string& mcVersion,
                            const ProgressFn& progressCb,
                            std::stop_token st,
                            std::string& outError) {
    const fs::path versionDir = sharedDir / "versions" / core::Utf8ToPath(mcVersion);
    const fs::path versionJsonPath = versionDir / core::Utf8ToPath(mcVersion + ".json");
    std::error_code ec;
    fs::create_directories(versionDir, ec);

    if (!fs::is_regular_file(versionJsonPath, ec)) {
        if (progressCb) progressCb(0.03f, i18n::Tr("Получение манифеста версий Mojang...", "Fetching Mojang version manifest..."));
        const auto versions = FetchVanillaVersions(true, st);
        const VersionEntry* entry = nullptr;
        for (const auto& v : versions) {
            if (v.id == mcVersion) {
                entry = &v;
                break;
            }
        }
        if (!entry) {
            outError = std::string(i18n::Tr("Версия Minecraft не найдена в манифесте Mojang: ", "Minecraft version not found in Mojang manifest: ")) + mcVersion;
            return false;
        }
        if (!DownloadWithSha1(entry->url, versionJsonPath, "", st, outError)) {
            return false;
        }
    }

    json vJson;
    {
        std::ifstream f(versionJsonPath);
        if (!f.is_open()) {
            outError = std::string(i18n::Tr("Не удалось прочитать JSON версии: ", "Failed to read version JSON: ")) + core::PathToUtf8(versionJsonPath);
            return false;
        }
        try {
            f >> vJson;
        } catch (...) {
            outError = std::string(i18n::Tr("Повреждён JSON версии: ", "Corrupted version JSON: ")) + core::PathToUtf8(versionJsonPath);
            return false;
        }
    }

    // Download client jar
    if (vJson.contains("downloads") && vJson["downloads"].contains("client")) {
        const auto& client = vJson["downloads"]["client"];
        const std::string clientUrl = client.value("url", "");
        const std::string clientSha1 = client.value("sha1", "");
        const fs::path clientJar = versionDir / core::Utf8ToPath(mcVersion + ".jar");
        if (progressCb) progressCb(0.08f, std::string(i18n::Tr("Проверка client.jar (", "Verifying client.jar (")) + mcVersion + ")...");
        if (!DownloadWithSha1(clientUrl, clientJar, clientSha1, st, outError)) {
            return false;
        }
    }

    // Download libraries & natives
    if (progressCb) progressCb(0.12f, i18n::Tr("Проверка библиотек...", "Verifying libraries..."));
    if (!EnsureLibrariesAndNatives(sharedDir, vJson, mcVersion, progressCb, 0.12f, 0.30f, st, outError)) {
        return false;
    }

    // Download asset index & objects
    if (vJson.contains("assetIndex") && vJson["assetIndex"].is_object()) {
        const auto& ai = vJson["assetIndex"];
        const std::string idxId = ai.value("id", mcVersion);
        const std::string idxUrl = ai.value("url", "");
        const std::string idxSha1 = ai.value("sha1", "");
        const fs::path idxPath = sharedDir / "assets" / "indexes" / core::Utf8ToPath(idxId + ".json");

        if (progressCb) progressCb(0.44f, i18n::Tr("Проверка индекса ассетов...", "Verifying asset index..."));
        if (!DownloadWithSha1(idxUrl, idxPath, idxSha1, st, outError)) {
            return false;
        }

        json idxJson;
        {
            std::ifstream f(idxPath);
            if (!f.is_open()) {
                outError = i18n::Tr("Не удалось открыть индекс ассетов", "Failed to open asset index");
                return false;
            }
            try {
                f >> idxJson;
            } catch (...) {
                outError = i18n::Tr("Повреждён индекс ассетов", "Corrupted asset index");
                return false;
            }
        }

        if (idxJson.contains("objects") && idxJson["objects"].is_object()) {
            const fs::path objectsDir = sharedDir / "assets" / "objects";
            std::vector<DownloadTask> assetTasks;
            std::set<std::string> uniqueHashes;

            for (auto it = idxJson["objects"].begin(); it != idxJson["objects"].end(); ++it) {
                if (!it.value().is_object()) continue;
                const std::string hash = it.value().value("hash", "");
                if (hash.size() < 2) continue;
                if (!uniqueHashes.insert(hash).second) continue;

                const std::string prefix = hash.substr(0, 2);
                const fs::path dest = objectsDir / prefix / hash;
                std::error_code aec;
                if (!fs::is_regular_file(dest, aec)) {
                    const std::string url = std::string(kMojangAssetsBase) + "/" + prefix + "/" + hash;
                    assetTasks.push_back({url, dest, hash});
                }
            }

            if (!assetTasks.empty()) {
                const bool ok = RunParallelDownloads(
                    assetTasks, 4,
                    [&](size_t done, size_t total) {
                        if (progressCb) {
                            const float p = 0.46f + 0.34f * (static_cast<float>(done) / static_cast<float>(total));
                            progressCb(p, std::string(i18n::Tr("Загрузка ассетов: ", "Downloading assets: ")) + std::to_string(done) + " / " + std::to_string(total));
                        }
                    },
                    st, outError);
                if (!ok) return false;
            }
        }
    }

    return true;
}

} // namespace

std::vector<VersionEntry> FetchVanillaVersions(bool includeSnapshots, std::stop_token st) {
    std::vector<VersionEntry> out;
    const auto res = core::http::GetString(kMojangManifestUrl, {}, st);
    if (!res.ok) return out;
    try {
        const json j = json::parse(res.body);
        if (!j.contains("versions") || !j["versions"].is_array()) return out;
        for (const auto& v : j["versions"]) {
            const std::string type = v.value("type", "");
            if (type == "release" || (includeSnapshots && type == "snapshot")) {
                out.push_back({v.value("id", ""), type, v.value("url", "")});
            }
        }
    } catch (...) {
    }
    return out;
}

std::vector<std::string> FetchNeoForgeVersions(const std::string& mcVersion, std::stop_token st) {
    std::vector<std::string> out;
    const std::string prefix = NeoForgePrefixForMc(mcVersion);
    if (prefix.empty()) return out;

    const auto res = core::http::GetString(kNeoForgeMavenVersionsUrl, {}, st);
    if (!res.ok) return out;
    try {
        const json j = json::parse(res.body);
        if (!j.contains("versions") || !j["versions"].is_array()) return out;
        for (const auto& v : j["versions"]) {
            if (!v.is_string()) continue;
            const std::string ver = v.get<std::string>();
            if (ver.rfind(prefix, 0) == 0) {
                out.push_back(ver);
            }
        }
        std::sort(out.begin(), out.end(), CompareNeoForgeVersionDesc);
    } catch (...) {
    }
    return out;
}

bool EvaluateRulesForWindows(const json& rules) {
    if (!rules.is_array() || rules.empty()) return true;
    bool allowed = false;
    for (const auto& rule : rules) {
        if (!rule.is_object()) continue;
        const std::string action = rule.value("action", "allow");
        bool matches = true;

        if (rule.contains("os") && rule["os"].is_object()) {
            const auto& os = rule["os"];
            if (os.contains("name") && os["name"].is_string()) {
                if (os["name"].get<std::string>() != "windows") {
                    matches = false;
                }
            }
            if (matches && os.contains("arch") && os["arch"].is_string()) {
                const std::string arch = os["arch"].get<std::string>();
                if (arch != "x64" && arch != "amd64" && arch != "x86_64") {
                    matches = false;
                }
            }
        }

        // Skip optional feature rules (e.g. demo user / custom resolution / quick play)
        if (matches && rule.contains("features") && rule["features"].is_object()) {
            matches = false;
        }

        if (matches) {
            allowed = (action == "allow");
        }
    }
    return allowed;
}

std::string MavenCoordToRelativePath(const std::string& coord) {
    std::string work = coord;
    std::string ext = "jar";
    const auto atPos = work.find('@');
    if (atPos != std::string::npos) {
        ext = work.substr(atPos + 1);
        work = work.substr(0, atPos);
    }

    std::vector<std::string> parts;
    std::stringstream ss(work);
    std::string item;
    while (std::getline(ss, item, ':')) {
        parts.push_back(item);
    }
    if (parts.size() < 3) return {};

    std::string group = parts[0];
    std::replace(group.begin(), group.end(), '.', '/');
    const std::string& artifact = parts[1];
    const std::string& version = parts[2];
    const std::string classifier = parts.size() >= 4 ? "-" + parts[3] : "";
    return group + "/" + artifact + "/" + version + "/" + artifact + "-" + version + classifier + "." + ext;
}

json MergeVersionJsons(const json& parent, const json& child) {
    json merged = parent;

    if (child.contains("id")) merged["id"] = child["id"];
    if (child.contains("mainClass")) merged["mainClass"] = child["mainClass"];
    if (child.contains("type")) merged["type"] = child["type"];

    // Merge libraries (child overrides parent with same group:artifact:classifier)
    std::vector<json> resultLibs;
    std::set<std::string> childKeys;
    if (child.contains("libraries") && child["libraries"].is_array()) {
        for (const auto& lib : child["libraries"]) {
            const std::string key = ExtractVersionKey(lib);
            if (!key.empty()) childKeys.insert(key);
            resultLibs.push_back(lib);
        }
    }
    if (parent.contains("libraries") && parent["libraries"].is_array()) {
        for (const auto& lib : parent["libraries"]) {
            const std::string key = ExtractVersionKey(lib);
            if (key.empty() || !childKeys.contains(key)) {
                resultLibs.push_back(lib);
            }
        }
    }
    merged["libraries"] = resultLibs;

    // Merge arguments
    if (child.contains("arguments") && child["arguments"].is_object()) {
        if (!merged.contains("arguments") || !merged["arguments"].is_object()) {
            merged["arguments"] = json::object();
        }
        for (const char* section : {"jvm", "game"}) {
            if (child["arguments"].contains(section) && child["arguments"][section].is_array()) {
                if (!merged["arguments"].contains(section) || !merged["arguments"][section].is_array()) {
                    merged["arguments"][section] = json::array();
                }
                for (const auto& arg : child["arguments"][section]) {
                    merged["arguments"][section].push_back(arg);
                }
            }
        }
    }

    return merged;
}

namespace {

std::string FindJavaExeInDir(const fs::path& root) {
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return {};
    for (auto it = fs::recursive_directory_iterator(
             root, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); ++it) {
        if (it.depth() >= 4) {
            it.disable_recursion_pending();
        }
        if (it->is_regular_file(ec)) {
            const std::string fname = core::ToLowerAscii(core::PathToUtf8(it->path().filename()));
            const std::string parent = core::ToLowerAscii(core::PathToUtf8(it->path().parent_path().filename()));
            if (fname == "java.exe" && parent == "bin") {
                return core::PathToUtf8(it->path());
            }
        }
    }
    return {};
}

bool IsNonEmptyFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec) && fs::file_size(p, ec) > 0 && !ec;
}

std::string ExtractGameArgValue(const json& versionJson, const std::string& flag) {
    if (!versionJson.contains("arguments") || !versionJson["arguments"].is_object()) return {};
    const auto& args = versionJson["arguments"];
    if (!args.contains("game") || !args["game"].is_array()) return {};

    bool takeNext = false;
    for (const auto& entry : args["game"]) {
        if (entry.is_string()) {
            const std::string val = entry.get<std::string>();
            if (takeNext) return val;
            if (val == flag) takeNext = true;
        } else if (entry.is_object() && entry.contains("values") && entry["values"].is_array()) {
            for (const auto& v : entry["values"]) {
                if (!v.is_string()) continue;
                const std::string val = v.get<std::string>();
                if (takeNext) return val;
                if (val == flag) takeNext = true;
            }
        }
    }
    return {};
}

bool IsNeoForgeInstallComplete(const fs::path& sharedDir,
                               const fs::path& nfJsonPath,
                               const std::string& mcVersion,
                               const std::string& loaderVersion) {
    if (!IsNonEmptyFile(nfJsonPath)) return false;

    json nfJson;
    {
        std::ifstream nf(nfJsonPath);
        if (!nf.is_open()) return false;
        try {
            nf >> nfJson;
        } catch (...) {
            return false;
        }
    }

    const fs::path nfClientJar =
        sharedDir / "libraries" / "net" / "neoforged" / "neoforge" /
        core::Utf8ToPath(loaderVersion) /
        core::Utf8ToPath("neoforge-" + loaderVersion + "-client.jar");
    if (!IsNonEmptyFile(nfClientJar)) {
        return false;
    }

    const std::string neoFormVer = ExtractGameArgValue(nfJson, "--fml.neoFormVersion");
    if (!neoFormVer.empty()) {
        const std::string dirName = mcVersion + "-" + neoFormVer;
        const fs::path srgJar =
            sharedDir / "libraries" / "net" / "minecraft" / "client" /
            core::Utf8ToPath(dirName) /
            core::Utf8ToPath("client-" + dirName + "-srg.jar");
        if (!IsNonEmptyFile(srgJar)) {
            return false;
        }
    }

    return true;
}

} // namespace

JavaEnsureResult EnsureJavaRuntime(const fs::path& sharedDir,
                                   const std::string& mcVersion,
                                   const std::string& currentJavaPath,
                                   ProgressFn progressCb,
                                   std::stop_token st) {
    JavaEnsureResult res;
    const int req = config::RequiredJavaMajorForMc(mcVersion);
    std::error_code ec;

    auto isUsablePath = [&](const std::string& p) {
        if (p.empty()) return false;
        const std::string lower = core::ToLowerAscii(p);
        const bool stripped =
            lower.find("\\starter\\jre_default\\") != std::string::npos ||
            lower.find("/starter/jre_default/") != std::string::npos;
        if (stripped) return false;
        if (!fs::is_regular_file(core::Utf8ToPath(p), ec)) return false;
        return config::IsJavaMajorCompatible(config::ParseJavaMajorFromPath(p), req);
    };

    if (isUsablePath(currentJavaPath)) {
        res.ok = true;
        res.javaPath = currentJavaPath;
        return res;
    }

    const fs::path runtimeBase = sharedDir / "runtime";
    const fs::path runtimeDir = runtimeBase / ("temurin-" + std::to_string(req));
    if (const std::string existing = FindJavaExeInDir(runtimeDir); !existing.empty()) {
        res.ok = true;
        res.javaPath = existing;
        return res;
    }

    const auto detected = config::DetectJavaInstallations();
    for (const auto& j : detected) {
        if (!j.isStrippedRuntime && config::IsJavaMajorCompatible(j.majorVersion, req) &&
            fs::is_regular_file(core::Utf8ToPath(j.path), ec)) {
            res.ok = true;
            res.javaPath = j.path;
            return res;
        }
    }

    // Download official Eclipse Temurin JRE (Java 8 / 17 / 21)
    fs::create_directories(runtimeBase, ec);
    const fs::path zipPath = runtimeBase / ("temurin-" + std::to_string(req) + ".zip");
    const std::string url =
        "https://api.adoptium.net/v3/binary/latest/" + std::to_string(req) +
        "/ga/windows/x64/jre/hotspot/normal/eclipse";

    if (progressCb) {
        progressCb(0.02f, std::string(i18n::Tr("Загрузка Java ", "Downloading Java ")) +
                              std::to_string(req) + " (Eclipse Temurin)...");
    }

    const auto dl = core::http::DownloadFile(
        url, zipPath,
        [&](uint64_t got, uint64_t total) {
            if (progressCb) {
                const float frac = total > 0 ? static_cast<float>(got) / static_cast<float>(total) : 0.4f;
                progressCb(0.02f + frac * 0.78f,
                           std::string(i18n::Tr("Загрузка Java ", "Downloading Java ")) +
                               std::to_string(req) + " (Eclipse Temurin): " + core::FormatBytes(got));
            }
        },
        {{}, 60000, 2}, st);
    if (!dl.ok) {
        fs::remove(zipPath, ec);
        res.error = std::string(i18n::Tr("Не удалось скачать Java ", "Failed to download Java ")) +
                    std::to_string(req) + ": " + dl.error;
        return res;
    }

    if (progressCb) {
        progressCb(0.84f, std::string(i18n::Tr("Распаковка Java ", "Extracting Java ")) +
                              std::to_string(req) + "...");
    }

    fs::remove_all(runtimeDir, ec);
    fs::create_directories(runtimeDir, ec);

    DWORD exitCode = 1;
    std::string procErr;
    const std::wstring tarCmd =
        L"tar.exe -xf \"" + zipPath.wstring() + L"\" -C \"" + runtimeDir.wstring() + L"\"";
    bool extracted = RunProcessCapture(tarCmd, runtimeDir, {}, st, exitCode, procErr) && exitCode == 0;

    if (!extracted && !st.stop_requested()) {
        exitCode = 1;
        procErr.clear();
        const std::wstring psCmd =
            L"powershell.exe -NoProfile -NonInteractive -Command \"Expand-Archive -LiteralPath '" +
            zipPath.wstring() + L"' -DestinationPath '" + runtimeDir.wstring() + L"' -Force\"";
        extracted = RunProcessCapture(psCmd, runtimeDir, {}, st, exitCode, procErr) && exitCode == 0;
    }

    fs::remove(zipPath, ec);

    if (!extracted) {
        res.error = !procErr.empty()
            ? procErr
            : (std::string(i18n::Tr("Не удалось распаковать архив Java ", "Failed to extract Java archive ")) +
               std::to_string(req) + " (code " + std::to_string(exitCode) + ")");
        return res;
    }

    const std::string foundJava = FindJavaExeInDir(runtimeDir);
    if (foundJava.empty()) {
        res.error = std::string(i18n::Tr("В архиве Java ", "java.exe not found inside Java ")) +
                    std::to_string(req) + i18n::Tr(" не найден java.exe", " archive");
        return res;
    }

    res.ok = true;
    res.javaPath = foundJava;
    res.downloaded = true;
    if (progressCb) {
        progressCb(1.0f, std::string("Java ") + std::to_string(req) +
                             i18n::Tr(" установлена", " installed"));
    }
    return res;
}

InstallResult ResolveEffectiveVersionJson(const fs::path& sharedDir,
                                          const config::InstanceConfig& inst) {
    InstallResult result;
    const fs::path vanillaJsonPath =
        sharedDir / "versions" / core::Utf8ToPath(inst.mcVersion) / core::Utf8ToPath(inst.mcVersion + ".json");
    std::ifstream vf(vanillaJsonPath);
    if (!vf.is_open()) {
        result.error = std::string(i18n::Tr("Не найден файл версии Vanilla: ", "Vanilla version file not found: ")) + core::PathToUtf8(vanillaJsonPath);
        return result;
    }

    json vanillaJson;
    try {
        vf >> vanillaJson;
    } catch (...) {
        result.error = i18n::Tr("Повреждён JSON версии Vanilla", "Corrupted Vanilla version JSON");
        return result;
    }

    if (inst.loader == config::LoaderType::Vanilla) {
        result.ok = true;
        result.effectiveVersionJson = std::move(vanillaJson);
        return result;
    }

    const std::string nfId = "neoforge-" + inst.loaderVersion;
    const fs::path nfJsonPath = sharedDir / "versions" / core::Utf8ToPath(nfId) / core::Utf8ToPath(nfId + ".json");
    std::ifstream nf(nfJsonPath);
    if (!nf.is_open()) {
        result.error = std::string(i18n::Tr("Не найден профиль NeoForge: ", "NeoForge profile not found: ")) + core::PathToUtf8(nfJsonPath);
        return result;
    }

    json nfJson;
    try {
        nf >> nfJson;
    } catch (...) {
        result.error = i18n::Tr("Повреждён JSON профиля NeoForge", "Corrupted NeoForge profile JSON");
        return result;
    }

    result.effectiveVersionJson = MergeVersionJsons(vanillaJson, nfJson);
    result.ok = true;
    return result;
}

InstallResult EnsureInstalled(const fs::path& sharedDir,
                              const config::InstanceConfig& inst,
                              const std::string& javaPath,
                              ProgressFn progressCb,
                              std::stop_token st) {
    InstallResult result;
    std::string err;

    std::error_code ec;
    fs::create_directories(sharedDir / "versions", ec);
    fs::create_directories(sharedDir / "libraries", ec);
    fs::create_directories(sharedDir / "assets" / "indexes", ec);
    fs::create_directories(sharedDir / "assets" / "objects", ec);
    fs::create_directories(sharedDir / "natives", ec);

    if (!EnsureVanillaInstalled(sharedDir, inst.mcVersion, progressCb, st, err)) {
        result.error = err;
        return result;
    }

    if (inst.loader == config::LoaderType::NeoForge) {
        if (inst.loaderVersion.empty()) {
            result.error = i18n::Tr("Не указана версия NeoForge", "NeoForge version not specified");
            return result;
        }
        const std::string nfId = "neoforge-" + inst.loaderVersion;
        const fs::path nfJsonPath =
            sharedDir / "versions" / core::Utf8ToPath(nfId) / core::Utf8ToPath(nfId + ".json");

        if (!IsNeoForgeInstallComplete(sharedDir, nfJsonPath, inst.mcVersion, inst.loaderVersion)) {
            // Remove any partial/corrupt NeoForge JSON before re-running installer
            fs::remove(nfJsonPath, ec);
            const fs::path installersDir = sharedDir / "installers";
            fs::create_directories(installersDir, ec);
            const std::string installerName = "neoforge-" + inst.loaderVersion + "-installer.jar";
            const fs::path installerPath = installersDir / core::Utf8ToPath(installerName);
            const std::string installerUrl =
                std::string(kNeoForgeMavenBase) + "/" + inst.loaderVersion + "/" + installerName;

            if (!fs::is_regular_file(installerPath, ec)) {
                if (progressCb) progressCb(0.82f, std::string(i18n::Tr("Скачивание установщика NeoForge ", "Downloading NeoForge installer ")) + inst.loaderVersion + "...");
                auto dlRes = core::http::DownloadFile(installerUrl, installerPath, {}, {}, st);
                if (!dlRes.ok) {
                    result.error = std::string(i18n::Tr("Не удалось скачать NeoForge: ", "Failed to download NeoForge: ")) + dlRes.error;
                    return result;
                }
            }

            // NeoForge installer requires launcher_profiles.json to exist in target dir
            const fs::path profilesPath = sharedDir / "launcher_profiles.json";
            if (!fs::is_regular_file(profilesPath, ec)) {
                std::ofstream pf(profilesPath, std::ios::binary | std::ios::trunc);
                pf << "{\"profiles\":{}}\n";
            }

            std::string installerJava = javaPath.empty() ? "java" : javaPath;
            const std::string jLower = core::ToLowerAscii(installerJava);
            const bool isStrippedJre =
                jLower.find("\\starter\\jre_default\\") != std::string::npos ||
                jLower.find("/starter/jre_default/") != std::string::npos;
            if (isStrippedJre || config::ParseJavaMajorFromPath(installerJava) < 17) {
                const auto javas = config::DetectJavaInstallations();
                for (const auto& j : javas) {
                    if (!j.isStrippedRuntime && j.majorVersion >= 21) {
                        installerJava = j.path;
                        break;
                    }
                }
                if (installerJava == javaPath) {
                    for (const auto& j : javas) {
                        if (!j.isStrippedRuntime && j.majorVersion >= 17) {
                            installerJava = j.path;
                            break;
                        }
                    }
                }
            }

            if (progressCb) progressCb(0.88f, i18n::Tr("Установка NeoForge ", "Installing NeoForge ") + inst.loaderVersion +
                                              i18n::Tr(" (может занять 30-90 сек.)...", " (may take 30-90s)..."));
            const std::wstring cmd =
                L"\"" + core::Utf8ToWide(installerJava) +
                L"\" -jar \"" + installerPath.wstring() +
                L"\" --installClient \"" + sharedDir.wstring() + L"\"";

            DWORD exitCode = 1;
            std::string lastErrorLine;
            bool sawMissingZipFs = false;
            const bool launched = RunProcessCapture(
                cmd, sharedDir,
                [&](const std::string& line) {
                    const std::string lowerLine = core::ToLowerAscii(line);
                    if (lowerLine.find("providernotfoundexception") != std::string::npos) {
                        sawMissingZipFs = true;
                        lastErrorLine = line;
                    } else if (lowerLine.find("failed to run processor") != std::string::npos ||
                               lowerLine.find("exception") != std::string::npos ||
                               lowerLine.find("error") != std::string::npos) {
                        lastErrorLine = line;
                    }
                    if (progressCb && !line.empty()) {
                        std::string shortLine = line.size() > 70 ? line.substr(0, 70) + "..." : line;
                        progressCb(0.91f, "NeoForge: " + shortLine);
                    }
                },
                st, exitCode, err);

            if (!launched || exitCode != 0 ||
                !IsNeoForgeInstallComplete(sharedDir, nfJsonPath, inst.mcVersion, inst.loaderVersion)) {
                fs::remove(nfJsonPath, ec);
                if (sawMissingZipFs) {
                    result.error = i18n::Tr(
                        "Выбранная Java не содержит модуль jdk.zipfs (например, урезанная JRE TLauncher). Выберите полную Java 21 (java-runtime-delta или Adoptium JDK 21) в настройках.",
                        "Selected Java is missing jdk.zipfs (e.g. TLauncher's stripped JRE). Choose full Java 21 (java-runtime-delta or Adoptium JDK 21) in settings.");
                } else if (!err.empty()) {
                    result.error = err;
                } else {
                    std::string msg = std::string(i18n::Tr("Установщик NeoForge завершился с кодом ", "NeoForge installer exited with code ")) +
                                      std::to_string(exitCode);
                    if (!lastErrorLine.empty()) {
                        msg += ": " + core::TruncateUtf8(lastErrorLine, 140);
                    }
                    result.error = std::move(msg);
                }
                return result;
            }
        }

        // Verify any NeoForge libraries referenced in its JSON
        auto nfResolve = ResolveEffectiveVersionJson(sharedDir, inst);
        if (!nfResolve.ok) {
            return nfResolve;
        }
        if (!EnsureLibrariesAndNatives(sharedDir, nfResolve.effectiveVersionJson, inst.mcVersion,
                                       progressCb, 0.94f, 0.05f, st, err)) {
            result.error = err;
            return result;
        }
        if (progressCb) progressCb(1.0f, i18n::Tr("Готово к запуску", "Ready to launch"));
        return nfResolve;
    }

    if (progressCb) progressCb(1.0f, i18n::Tr("Готово к запуску", "Ready to launch"));
    return ResolveEffectiveVersionJson(sharedDir, inst);
}

void SyncOfflineLanHelperMod(const fs::path& sharedDir,
                             const fs::path& instanceDir,
                             const config::InstanceConfig& inst,
                             bool enabled,
                             std::stop_token st) {
    std::error_code ec;
    const fs::path modsDir = instanceDir / "mods";
    const fs::path targetJar = modsDir / kOfflineLanInstanceFile;

    if (!enabled) {
        if (fs::exists(targetJar, ec)) {
            fs::remove(targetJar, ec);
        }
        return;
    }

    if (inst.loader != config::LoaderType::NeoForge || inst.mcVersion != "1.21.1") {
        return;
    }

    fs::create_directories(modsDir, ec);

    // If user already has LAN Server Properties installed manually, avoid duplicate mod ID crash
    for (const auto& entry : fs::directory_iterator(modsDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string fname = core::ToLowerAscii(core::PathToUtf8(entry.path().filename()));
        if (fname.rfind("lanserverproperties", 0) == 0 && fname.ends_with(".jar")) {
            if (fs::exists(targetJar, ec)) {
                fs::remove(targetJar, ec);
            }
            return;
        }
    }

    const fs::path cacheDir = sharedDir / "mods_cache";
    const fs::path cacheJar = cacheDir / kOfflineLanCacheFile;
    fs::create_directories(cacheDir, ec);

    if (!CheckFileSha1(cacheJar, kOfflineLanModSha1, st)) {
        std::string dlErr;
        if (!DownloadWithSha1(kOfflineLanModUrl, cacheJar, kOfflineLanModSha1, st, dlErr)) {
            // Non-fatal: do not block game launch if Modrinth CDN is unreachable
            return;
        }
    }

    if (!CheckFileSha1(targetJar, kOfflineLanModSha1, st)) {
        fs::copy_file(cacheJar, targetJar, fs::copy_options::overwrite_existing, ec);
    }
}

} // namespace mcl::installer
