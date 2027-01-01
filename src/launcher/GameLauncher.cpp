#include "launcher/GameLauncher.h"
#include "core/Crypto.h"
#include "core/Encoding.h"
#include "core/Logger.h"
#include "core/WinHandles.h"
#include "i18n/I18n.h"
#include "installer/MojangInstaller.h"
#include "stats/StatsTracker.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <set>
#include <sstream>

namespace mcl::launcher {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::wstring QuoteWinArg(const std::string& argUtf8) {
    const std::wstring arg = core::Utf8ToWide(argUtf8);
    if (arg.empty()) return L"\"\"";
    const bool needsQuotes = arg.find_first_of(L" \t\n\v\"") != std::wstring::npos;
    if (!needsQuotes) return arg;

    std::wstring out;
    out.push_back(L'"');
    size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            out.push_back(c);
            backslashes = 0;
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::string ReplacePlaceholders(std::string value,
                                const std::vector<std::pair<std::string, std::string>>& vars) {
    for (const auto& [k, v] : vars) {
        size_t pos = 0;
        while ((pos = value.find(k, pos)) != std::string::npos) {
            value.replace(pos, k.size(), v);
            pos += v.size();
        }
    }
    return value;
}

std::vector<std::string> SplitJvmArgs(const std::string& raw) {
    std::vector<std::string> args;
    std::string current;
    bool inQuotes = false;
    for (char c : raw) {
        if (c == '"') {
            inQuotes = !inQuotes;
        } else if ((c == ' ' || c == '\t') && !inQuotes) {
            if (!current.empty()) {
                args.push_back(current);
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) {
        args.push_back(current);
    }
    return args;
}

void AppendRuleFilteredArgs(const json& arr,
                            const std::vector<std::pair<std::string, std::string>>& vars,
                            std::vector<std::string>& out) {
    if (!arr.is_array()) return;
    for (const auto& item : arr) {
        if (item.is_string()) {
            out.push_back(ReplacePlaceholders(item.get<std::string>(), vars));
        } else if (item.is_object()) {
            if (item.contains("rules") && !installer::EvaluateRulesForWindows(item["rules"])) {
                continue;
            }
            if (!item.contains("value")) continue;
            const auto& val = item["value"];
            if (val.is_string()) {
                out.push_back(ReplacePlaceholders(val.get<std::string>(), vars));
            } else if (val.is_array()) {
                for (const auto& sub : val) {
                    if (sub.is_string()) {
                        out.push_back(ReplacePlaceholders(sub.get<std::string>(), vars));
                    }
                }
            }
        }
    }
}

std::string BuildClasspath(const fs::path& sharedDir,
                           const std::string& mcVersion,
                           const json& versionJson,
                           bool includeVanillaClientJar) {
    const fs::path libsDir = sharedDir / "libraries";
    std::vector<std::string> entries;
    std::set<std::string> seenLower;

    auto addJar = [&](const fs::path& p) {
        std::error_code ec;
        if (!fs::is_regular_file(p, ec)) return;
        const std::string s = core::PathToUtf8(p);
        const std::string key = core::ToLowerAscii(s);
        if (seenLower.insert(key).second) {
            entries.push_back(s);
        }
    };

    if (versionJson.contains("libraries") && versionJson["libraries"].is_array()) {
        for (const auto& lib : versionJson["libraries"]) {
            if (lib.contains("rules") && !installer::EvaluateRulesForWindows(lib["rules"])) {
                continue;
            }
            if (lib.contains("downloads") && lib["downloads"].contains("artifact")) {
                const std::string rel = lib["downloads"]["artifact"].value("path", "");
                if (!rel.empty()) {
                    addJar(libsDir / core::Utf8ToPath(rel));
                }
            } else if (lib.contains("name") && lib["name"].is_string()) {
                const std::string rel = installer::MavenCoordToRelativePath(lib["name"].get<std::string>());
                if (!rel.empty()) {
                    addJar(libsDir / core::Utf8ToPath(rel));
                }
            }
        }
    }

    if (includeVanillaClientJar) {
        const fs::path clientJar = sharedDir / "versions" / core::Utf8ToPath(mcVersion) / core::Utf8ToPath(mcVersion + ".jar");
        addJar(clientJar);
    }

    std::string cp;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (i > 0) cp.push_back(';');
        cp += entries[i];
    }
    return cp;
}

struct WindowProbeCtx {
    DWORD targetPid = 0;
    bool found = false;
};

BOOL CALLBACK EnumGameWindowsProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<WindowProbeCtx*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->targetPid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
    RECT rc{};
    if (!GetWindowRect(hwnd, &rc)) return TRUE;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w >= 120 && h >= 120) {
        ctx->found = true;
        return FALSE;
    }
    return TRUE;
}

bool HasVisibleGameWindow(DWORD pid) {
    WindowProbeCtx ctx{pid, false};
    EnumWindows(EnumGameWindowsProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

} // namespace

static uint64_t ParseJvmSizeBytes(std::string_view val) {
    if (val.empty()) return 0;
    uint64_t mult = 1;
    char suffix = val.back();
    if (suffix == 'k' || suffix == 'K') { mult = 1024ULL; val.remove_suffix(1); }
    else if (suffix == 'm' || suffix == 'M') { mult = 1024ULL * 1024ULL; val.remove_suffix(1); }
    else if (suffix == 'g' || suffix == 'G') { mult = 1024ULL * 1024ULL * 1024ULL; val.remove_suffix(1); }
    if (val.empty()) return 0;
    uint64_t num = 0;
    for (char c : val) {
        if (c < '0' || c > '9') return 0;
        num = num * 10 + static_cast<uint64_t>(c - '0');
    }
    return num * mult;
}

std::vector<std::string> SanitizeJvmArgs(std::vector<std::string> args) {
    constexpr std::string_view kResPrefix = "-XX:ReservedCodeCacheSize=";
    constexpr std::string_view kNonProfPrefix = "-XX:NonProfiledCodeHeapSize=";
    constexpr std::string_view kProfPrefix = "-XX:ProfiledCodeHeapSize=";

    int reservedIdx = -1;
    uint64_t reservedBytes = 0;
    uint64_t nonProfBytes = 0;
    uint64_t profBytes = 0;

    for (size_t i = 0; i < args.size(); ++i) {
        std::string_view a = args[i];
        if (a.rfind(kResPrefix, 0) == 0) {
            reservedIdx = static_cast<int>(i);
            reservedBytes = ParseJvmSizeBytes(a.substr(kResPrefix.size()));
        } else if (a.rfind(kNonProfPrefix, 0) == 0) {
            nonProfBytes = ParseJvmSizeBytes(a.substr(kNonProfPrefix.size()));
        } else if (a.rfind(kProfPrefix, 0) == 0) {
            profBytes = ParseJvmSizeBytes(a.substr(kProfPrefix.size()));
        }
    }

    constexpr uint64_t kHeadroom = 16ULL * 1024ULL * 1024ULL;
    if (reservedIdx >= 0 && reservedBytes > 0 && (nonProfBytes + profBytes) > 0 &&
        (nonProfBytes + profBytes + kHeadroom) > reservedBytes) {
        const uint64_t neededMb = ((nonProfBytes + profBytes) / (1024ULL * 1024ULL)) + 32ULL;
        args[static_cast<size_t>(reservedIdx)] = std::string(kResPrefix) + std::to_string(neededMb) + "M";
    }
    return args;
}

LaunchCommand BuildLaunchCommand(const LaunchOptions& opts, const json& versionJson) {
    LaunchCommand cmd;
    cmd.executable = opts.launcherConfig.EffectiveJavaPath(opts.instance);
    const std::string playerName = opts.launcherConfig.playerName.empty()
        ? "Player" : opts.launcherConfig.playerName;
    const std::string customUuid = config::NormalizeUuidString(opts.launcherConfig.customUuid);
    cmd.offlineUuid = customUuid.empty() ? core::crypto::OfflineUuid(playerName) : customUuid;

    const int maxRamMb = std::max(512, opts.launcherConfig.EffectiveRamMb(opts.instance));
    const int minRamMb = std::min(maxRamMb, std::max(512, std::min(1024, maxRamMb / 2)));

    const fs::path libsDir = opts.sharedDir / "libraries";
    const fs::path assetsDir = opts.sharedDir / "assets";
    const fs::path nativesDir = opts.sharedDir / "natives" / core::Utf8ToPath(opts.instance.mcVersion);

    std::string assetIndex = opts.instance.mcVersion;
    if (versionJson.contains("assetIndex") && versionJson["assetIndex"].contains("id")) {
        assetIndex = versionJson["assetIndex"]["id"].get<std::string>();
    }
    const std::string versionId = versionJson.value("id", opts.instance.mcVersion);
    const std::string mainClass = versionJson.value("mainClass", "net.minecraft.client.main.Main");
    const bool includeVanillaJar = (mainClass != "cpw.mods.bootstraplauncher.BootstrapLauncher");
    const std::string classpath = BuildClasspath(opts.sharedDir, opts.instance.mcVersion, versionJson, includeVanillaJar);

    const std::vector<std::pair<std::string, std::string>> vars = {
        {"${auth_player_name}", playerName},
        {"${version_name}", versionId},
        {"${game_directory}", core::PathToUtf8(opts.instanceDir)},
        {"${assets_root}", core::PathToUtf8(assetsDir)},
        {"${assets_index_name}", assetIndex},
        {"${auth_uuid}", cmd.offlineUuid},
        {"${auth_access_token}", "0"},
        {"${clientid}", "0"},
        {"${auth_xuid}", "0"},
        {"${user_type}", "legacy"},
        {"${version_type}", "release"},
        {"${user_properties}", "{}"},
        {"${natives_directory}", core::PathToUtf8(nativesDir)},
        {"${launcher_name}", "MCLauncher"},
        {"${launcher_version}", "1.0"},
        {"${library_directory}", core::PathToUtf8(libsDir)},
        {"${classpath_separator}", ";"},
        {"${classpath}", classpath}
    };

    // Memory & custom JVM flags
    cmd.args.push_back("-Xms" + std::to_string(minRamMb) + "M");
    cmd.args.push_back("-Xmx" + std::to_string(maxRamMb) + "M");
    const auto userJvm = SanitizeJvmArgs(SplitJvmArgs(opts.launcherConfig.EffectiveJvmArgs(opts.instance)));
    cmd.args.insert(cmd.args.end(), userJvm.begin(), userJvm.end());

    // Version JVM arguments
    bool hasCpArg = false;
    if (versionJson.contains("arguments") && versionJson["arguments"].contains("jvm")) {
        const size_t before = cmd.args.size();
        AppendRuleFilteredArgs(versionJson["arguments"]["jvm"], vars, cmd.args);
        for (size_t i = before; i < cmd.args.size(); ++i) {
            if (cmd.args[i] == "-cp" || cmd.args[i] == "-classpath") {
                hasCpArg = true;
                break;
            }
        }
    }
    if (!hasCpArg) {
        cmd.args.push_back("-Djava.library.path=" + core::PathToUtf8(nativesDir));
        cmd.args.push_back("-cp");
        cmd.args.push_back(classpath);
    }

    cmd.args.push_back(mainClass);

    // Game arguments
    if (versionJson.contains("arguments") && versionJson["arguments"].contains("game")) {
        AppendRuleFilteredArgs(versionJson["arguments"]["game"], vars, cmd.args);
    } else if (versionJson.contains("minecraftArguments") && versionJson["minecraftArguments"].is_string()) {
        const auto legacy = SplitJvmArgs(versionJson["minecraftArguments"].get<std::string>());
        for (const auto& a : legacy) {
            cmd.args.push_back(ReplacePlaceholders(a, vars));
        }
    }

    // Build escaped Windows command line
    std::wstring line = QuoteWinArg(cmd.executable);
    for (const auto& a : cmd.args) {
        line.push_back(L' ');
        line += QuoteWinArg(a);
    }
    cmd.fullCommandLine = std::move(line);
    return cmd;
}

GameLauncher::~GameLauncher() {
    WaitAndShutdown();
}

std::string GameLauncher::RunningInstanceId() const {
    std::lock_guard lock(mutex_);
    return runningInstanceId_;
}

uint64_t GameLauncher::CurrentSessionSeconds() const {
    if (!running_.load(std::memory_order_acquire)) return 0;
    const uint64_t start = sessionStartEpoch_.load(std::memory_order_acquire);
    const uint64_t now = static_cast<uint64_t>(std::time(nullptr));
    return now >= start ? (now - start) : 0;
}

bool GameLauncher::StartGame(const LaunchOptions& opts,
                             const json& versionJson,
                             std::function<void()> onStarted,
                             std::function<void(const GameExitInfo&)> onExited,
                             std::function<void()> onGameWindowVisible) {
    if (running_.load(std::memory_order_acquire)) {
        return false;
    }

    if (monitorThread_.joinable()) {
        monitorThread_.join();
    }

    std::error_code ec;
    fs::create_directories(opts.instanceDir, ec);
    fs::create_directories(opts.instanceDir / "logs", ec);
    fs::create_directories(opts.sharedDir / "natives" / core::Utf8ToPath(opts.instance.mcVersion), ec);
    const LaunchCommand cmd = BuildLaunchCommand(opts, versionJson);
    core::log::Info("Launch", "Starting " + opts.instance.name + " (" + opts.instance.LoaderBadge() +
                                  ") | java=" + cmd.executable +
                                  " | uuid=" + (config::NormalizeUuidString(opts.launcherConfig.customUuid).empty() ? "offline" : "custom") +
                                  " | ram=" + std::to_string(opts.launcherConfig.EffectiveRamMb(opts.instance)) + "MB");

    {
        std::lock_guard lock(mutex_);
        runningInstanceId_ = opts.instance.id;
    }
    killRequested_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);

    monitorThread_ = std::jthread([this, cmd, instId = opts.instance.id, instDir = opts.instanceDir,
                                   onStarted = std::move(onStarted),
                                   onExited = std::move(onExited),
                                   onGameWindowVisible = std::move(onGameWindowVisible)](std::stop_token st) {
        GameExitInfo info;
        info.instanceId = instId;

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};

        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        const fs::path gameOutLogPath = instDir / "logs" / "launcher_game_output.log";
        core::ScopedHandle hOutLog(CreateFileW(
            gameOutLogPath.c_str(),
            GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            &sa,
            CREATE_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));

        BOOL inheritHandles = FALSE;
        DWORD creationFlags = CREATE_NEW_PROCESS_GROUP;
        if (hOutLog) {
            si.dwFlags |= STARTF_USESTDHANDLES;
            si.hStdOutput = hOutLog.get();
            si.hStdError = hOutLog.get();
            si.hStdInput = INVALID_HANDLE_VALUE;
            inheritHandles = TRUE;
            creationFlags |= CREATE_NO_WINDOW;
        }

        std::wstring mutableCmd = cmd.fullCommandLine;
        const std::wstring workDirW = instDir.wstring();
        const auto launchFileTime = fs::file_time_type::clock::now();
        const auto startSteady = std::chrono::steady_clock::now();
        sessionStartEpoch_.store(static_cast<uint64_t>(std::time(nullptr)), std::memory_order_release);

        const BOOL ok = CreateProcessW(
            nullptr,
            mutableCmd.data(),
            nullptr, nullptr,
            inheritHandles,
            creationFlags,
            nullptr,
            workDirW.c_str(),
            &si,
            &pi);
        hOutLog.reset(); // Parent doesn't need log handle once child inherits it

        if (!ok) {
            const DWORD winErr = GetLastError();
            running_.store(false, std::memory_order_release);
            {
                std::lock_guard lock(mutex_);
                runningInstanceId_.clear();
            }
            info.launchFailed = true;
            info.error = std::string(i18n::Tr("Не удалось запустить Java (", "Failed to launch Java (")) + cmd.executable + i18n::Tr("), код ошибки Windows: ", "), Windows error code: ") + std::to_string(winErr);
            core::log::Error("Launch", "CreateProcessW failed (err=" + std::to_string(winErr) + ") java=" + cmd.executable);
            if (onExited) onExited(info);
            return;
        }

        core::ScopedHandle hProcess(pi.hProcess);
        core::ScopedHandle hThread(pi.hThread);

        if (onStarted) onStarted();

        bool windowNotified = false;
        for (;;) {
            if (killRequested_.load(std::memory_order_acquire)) {
                TerminateProcess(hProcess.get(), 1);
                WaitForSingleObject(hProcess.get(), 3000);
                break;
            }
            const DWORD pollMs = windowNotified ? 250u : 120u;
            const DWORD waitRes = WaitForSingleObject(hProcess.get(), pollMs);
            if (waitRes == WAIT_OBJECT_0) {
                break;
            }
            if (!windowNotified && HasVisibleGameWindow(pi.dwProcessId)) {
                windowNotified = true;
                if (onGameWindowVisible) onGameWindowVisible();
            }
            if (st.stop_requested()) {
                // On launcher shutdown, do not kill user's Minecraft — detach cleanly
                break;
            }
        }

        if (!st.stop_requested() || killRequested_.load(std::memory_order_acquire)) {
            DWORD exitCode = 0;
            GetExitCodeProcess(hProcess.get(), &exitCode);
            const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - startSteady);
            info.durationSeconds = static_cast<uint64_t>(std::max<int64_t>(0, elapsed.count()));
            info.exitCode = static_cast<uint32_t>(exitCode);
            info.crashed = stats::RecordSessionResult(instDir, info.durationSeconds, info.exitCode, launchFileTime);
            core::log::Info("Launch", "Game exited | code=" + std::to_string(info.exitCode) +
                                          " | duration=" + std::to_string(info.durationSeconds) + "s" +
                                          " | crashed=" + std::string(info.crashed ? "true" : "false"));
        }

        running_.store(false, std::memory_order_release);
        {
            std::lock_guard lock(mutex_);
            runningInstanceId_.clear();
        }
        if (onExited) onExited(info);
    });

    return true;
}

void GameLauncher::TerminateRunningGame() {
    killRequested_.store(true, std::memory_order_release);
}

void GameLauncher::WaitAndShutdown() {
    if (monitorThread_.joinable()) {
        monitorThread_.request_stop();
        monitorThread_.join();
    }
    running_.store(false, std::memory_order_release);
}

} // namespace mcl::launcher
