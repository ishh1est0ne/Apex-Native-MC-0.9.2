#include "config/Config.h"
#include "core/Encoding.h"
#include "i18n/I18n.h"

#include <nlohmann/json.hpp>

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>

namespace mcl::config {

using json = nlohmann::json;
namespace fs = std::filesystem;

std::string LoaderTypeToString(LoaderType loader) {
    switch (loader) {
        case LoaderType::NeoForge: return "neoforge";
        case LoaderType::Forge:    return "forge";
        default:                   return "vanilla";
    }
}

LoaderType LoaderTypeFromString(const std::string& s) {
    const std::string lower = core::ToLowerAscii(s);
    if (lower == "neoforge") return LoaderType::NeoForge;
    if (lower == "forge") return LoaderType::Forge;
    return LoaderType::Vanilla;
}

std::string InstanceKindToString(InstanceKind kind) {
    return kind == InstanceKind::Network ? "network" : "local";
}

InstanceKind InstanceKindFromString(const std::string& s) {
    return core::ToLowerAscii(s) == "network" ? InstanceKind::Network : InstanceKind::Local;
}

std::string InstanceConfig::LoaderBadge() const {
    if (loader == LoaderType::NeoForge) {
        if (!loaderVersion.empty()) {
            return "NeoForge " + mcVersion + " (" + loaderVersion + ")";
        }
        return "NeoForge " + mcVersion;
    }
    if (loader == LoaderType::Forge) {
        if (!loaderVersion.empty()) {
            return "Forge " + mcVersion + " (" + loaderVersion + ")";
        }
        return "Forge " + mcVersion;
    }
    return "Vanilla " + mcVersion;
}

const InstanceConfig* LauncherConfig::FindInstance(const std::string& id) const {
    for (const auto& inst : instances) {
        if (inst.id == id) return &inst;
    }
    return nullptr;
}

InstanceConfig* LauncherConfig::FindInstance(const std::string& id) {
    for (auto& inst : instances) {
        if (inst.id == id) return &inst;
    }
    return nullptr;
}

std::string LauncherConfig::GenerateUniqueInstanceId(const std::string& displayName) const {
    const std::string base = core::SanitizeInstanceFolderName(displayName);
    auto exists = [&](const std::string& candidate) {
        return FindInstance(candidate) != nullptr;
    };
    if (!exists(base)) return base;
    for (int i = 2; i < 1000; ++i) {
        std::string candidate = base + "_" + std::to_string(i);
        if (!exists(candidate)) return candidate;
    }
    return base + "_inst";
}

int LauncherConfig::EffectiveRamMb(const InstanceConfig& inst) const {
    return inst.ramMb > 0 ? inst.ramMb : defaultRamMb;
}

std::string LauncherConfig::EffectiveJavaPath(const InstanceConfig& inst) const {
    if (!inst.customJavaPath.empty()) return inst.customJavaPath;
    if (!javaPath.empty()) return javaPath;
    return "java";
}

std::string LauncherConfig::EffectiveJvmArgs(const InstanceConfig& inst) const {
    return !inst.customJvmArgs.empty() ? inst.customJvmArgs : defaultJvmArgs;
}

namespace {

json InstanceToJson(const InstanceConfig& inst) {
    return json{
        {"id", inst.id},
        {"name", inst.name},
        {"mc_version", inst.mcVersion},
        {"loader", LoaderTypeToString(inst.loader)},
        {"loader_version", inst.loaderVersion},
        {"kind", InstanceKindToString(inst.kind)},
        {"manifest_url", inst.manifestUrl},
        {"auth_token", inst.authToken},
        {"pack_version", inst.packVersion},
        {"last_sync_time", inst.lastSyncTime},
        {"ram_mb", inst.ramMb},
        {"custom_java_path", inst.customJavaPath},
        {"custom_jvm_args", inst.customJvmArgs}
    };
}

InstanceConfig InstanceFromJson(const json& j) {
    InstanceConfig inst;
    inst.id = j.value("id", "");
    inst.name = j.value("name", inst.id);
    inst.mcVersion = j.value("mc_version", "1.21.1");
    inst.loader = LoaderTypeFromString(j.value("loader", "vanilla"));
    inst.loaderVersion = j.value("loader_version", "");
    inst.kind = InstanceKindFromString(j.value("kind", "local"));
    inst.manifestUrl = j.value("manifest_url", "");
    inst.authToken = j.value("auth_token", "");
    inst.packVersion = j.value("pack_version", "");
    inst.lastSyncTime = j.value("last_sync_time", "");
    inst.ramMb = j.value("ram_mb", 0);
    inst.customJavaPath = j.value("custom_java_path", "");
    inst.customJvmArgs = j.value("custom_jvm_args", "");
    if (inst.id.empty()) {
        inst.id = core::SanitizeInstanceFolderName(inst.name);
    }
    return inst;
}

std::string ReadEnvVarUtf8(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return {};
    std::wstring buf(needed, L'\0');
    DWORD len = GetEnvironmentVariableW(name, buf.data(), needed);
    if (len == 0) return {};
    buf.resize(len);
    return core::WideToUtf8(buf);
}

} // namespace

std::string ReadPreferredLanguage() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\ApexNativeMC", 0, KEY_READ, &hKey) != ERROR_SUCCESS || !hKey) {
        return "ru";
    }
    wchar_t buf[32]{};
    DWORD bytes = sizeof(buf);
    DWORD type = 0;
    const LONG rc = RegQueryValueExW(hKey, L"Language", nullptr, &type, reinterpret_cast<LPBYTE>(buf), &bytes);
    RegCloseKey(hKey);
    if (rc != ERROR_SUCCESS || type != REG_SZ) return "ru";
    const std::string val = core::ToLowerAscii(core::WideToUtf8(buf));
    return (val == "en") ? "en" : "ru";
}

void WritePreferredLanguage(const std::string& langCode) {
    const std::string norm = (core::ToLowerAscii(langCode) == "en") ? "en" : "ru";
    const std::wstring wide = (norm == "en") ? L"en" : L"ru";
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\ApexNativeMC", 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &hKey, nullptr) == ERROR_SUCCESS && hKey) {
        const DWORD bytes = static_cast<DWORD>((wide.size() + 1) * sizeof(wchar_t));
        RegSetValueExW(hKey, L"Language", 0, REG_SZ, reinterpret_cast<const BYTE*>(wide.c_str()), bytes);
        RegCloseKey(hKey);
    }
}

bool IsValidUuidString(std::string_view s) {
    const std::string t = core::Trim(s);
    if (t.size() == 32) {
        return std::all_of(t.begin(), t.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
    }
    if (t.size() == 36) {
        for (size_t i = 0; i < 36; ++i) {
            if (i == 8 || i == 13 || i == 18 || i == 23) {
                if (t[i] != '-') return false;
            } else if (!std::isxdigit(static_cast<unsigned char>(t[i]))) {
                return false;
            }
        }
        return true;
    }
    return false;
}

std::string NormalizeUuidString(std::string_view s) {
    if (!IsValidUuidString(s)) return {};
    std::string hex;
    hex.reserve(32);
    for (unsigned char c : core::Trim(s)) {
        if (c != '-') {
            hex.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    if (hex.size() != 32) return {};
    return hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) + "-" +
           hex.substr(16, 4) + "-" + hex.substr(20, 12);
}

LauncherConfig LoadConfig(const fs::path& path) {
    LauncherConfig cfg;
    cfg.language = ReadPreferredLanguage();
    std::ifstream file(path);
    if (!file.is_open()) {
        auto javas = DetectJavaInstallations();
        if (!javas.empty()) {
            cfg.javaPath = javas.front().path;
        }
        return cfg;
    }

    try {
        json j;
        file >> j;
        cfg.playerName = j.value("player_name", "Player");
        cfg.customUuid = NormalizeUuidString(j.value("custom_uuid", ""));
        cfg.javaPath = j.value("java_path", "");
        cfg.defaultRamMb = std::clamp(j.value("default_ram_mb", 4096), 512, 65536);
        cfg.defaultJvmArgs = j.value("default_jvm_args", cfg.defaultJvmArgs);

        if (j.contains("theme_id") && j["theme_id"].is_string()) {
            cfg.themeId = j["theme_id"].get<std::string>();
        } else {
            // Backward compatibility with legacy theme_style + theme_mode / theme
            std::string style = core::ToLowerAscii(j.value("theme_style", j.value("theme", "obsidian")));
            std::string mode = core::ToLowerAscii(j.value("theme_mode", "dark"));
            if (style != "industrial") style = "obsidian";
            if (mode != "light") mode = "dark";
            cfg.themeId = style + "_" + mode;
        }

        cfg.discordRpcEnabled = j.value("discord_rpc_enabled", true);
        cfg.minimizeToTrayOnLaunch = j.value("minimize_to_tray_on_launch", true);
        cfg.offlineLanEnabled = j.value("offline_lan_enabled", true);
        if (j.contains("language") && j["language"].is_string()) {
            cfg.language = (core::ToLowerAscii(j["language"].get<std::string>()) == "en") ? "en" : "ru";
        } else {
            cfg.language = ReadPreferredLanguage();
        }
        cfg.updateManifestUrl = j.value("update_manifest_url", "");
        cfg.selectedInstanceId = j.value("selected_instance_id", "");

        if (j.contains("instances") && j["instances"].is_array()) {
            for (const auto& item : j["instances"]) {
                if (item.is_object()) {
                    cfg.instances.push_back(InstanceFromJson(item));
                }
            }
        }
    } catch (...) {
        // Return defaults if config is corrupted
    }

    if (cfg.javaPath.empty()) {
        auto javas = DetectJavaInstallations();
        if (!javas.empty()) {
            cfg.javaPath = javas.front().path;
        }
    }

    if (!cfg.instances.empty() && !cfg.FindInstance(cfg.selectedInstanceId)) {
        cfg.selectedInstanceId = cfg.instances.front().id;
    }
    return cfg;
}

bool SaveConfig(const fs::path& path, const LauncherConfig& cfg) {
    try {
        std::error_code ec;
        if (path.has_parent_path()) {
            fs::create_directories(path.parent_path(), ec);
        }

        json j;
        j["player_name"] = cfg.playerName;
        j["custom_uuid"] = NormalizeUuidString(cfg.customUuid);
        j["java_path"] = cfg.javaPath;
        j["default_ram_mb"] = cfg.defaultRamMb;
        j["default_jvm_args"] = cfg.defaultJvmArgs;
        j["theme_id"] = cfg.themeId;
        j["language"] = cfg.language;
        j["discord_rpc_enabled"] = cfg.discordRpcEnabled;
        j["minimize_to_tray_on_launch"] = cfg.minimizeToTrayOnLaunch;
        j["offline_lan_enabled"] = cfg.offlineLanEnabled;
        j["update_manifest_url"] = cfg.updateManifestUrl;
        j["selected_instance_id"] = cfg.selectedInstanceId;
        j["instances"] = json::array();
        for (const auto& inst : cfg.instances) {
            j["instances"].push_back(InstanceToJson(inst));
        }

        fs::path tmpPath = path;
        tmpPath += L".tmp";
        {
            std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) return false;
            const std::string dumped = j.dump(2);
            out.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
            if (!out) return false;
        }

        const bool ok = MoveFileExW(tmpPath.c_str(), path.c_str(),
                                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
        if (ok) {
            WritePreferredLanguage(cfg.language);
        }
        return ok;
    } catch (...) {
        return false;
    }
}

int ParseJavaMajorFromPath(const std::string& pathOrLabel) {
    const std::string lower = core::ToLowerAscii(pathOrLabel);
    if (lower.find("java-runtime-delta") != std::string::npos) return 21;
    if (lower.find("java-runtime-gamma") != std::string::npos) return 17;
    if (lower.find("java-runtime-beta") != std::string::npos)  return 17;
    if (lower.find("java-runtime-alpha") != std::string::npos) return 16;
    if (lower.find("jre-legacy") != std::string::npos)         return 8;

    static const char* const kPrefixes[] = {
        "jdk-", "jdk", "jre-", "jre", "java-", "temurin-", "zulu-", "corretto-", "semeru-", "liberica-"
    };
    for (const char* pfx : kPrefixes) {
        const std::string p = pfx;
        size_t pos = 0;
        while ((pos = lower.find(p, pos)) != std::string::npos) {
            const size_t numStart = pos + p.size();
            if (numStart < lower.size() && std::isdigit(static_cast<unsigned char>(lower[numStart]))) {
                // Ensure prefix starts at a word boundary
                const bool atBoundary = (pos == 0) ||
                    (!std::isalnum(static_cast<unsigned char>(lower[pos - 1])));
                if (atBoundary) {
                    int val = 0;
                    size_t i = numStart;
                    while (i < lower.size() && std::isdigit(static_cast<unsigned char>(lower[i]))) {
                        val = val * 10 + (lower[i] - '0');
                        ++i;
                    }
                    if (val == 1 && i + 1 < lower.size() && lower[i] == '.' &&
                        std::isdigit(static_cast<unsigned char>(lower[i + 1]))) {
                        return lower[i + 1] - '0';
                    }
                    if (val >= 8 && val <= 30) {
                        return val;
                    }
                }
            }
            pos = numStart;
        }
    }
    return 0;
}

int RequiredJavaMajorForMc(const std::string& mcVersion) {
    int major = 0, minor = 0, patch = 0;
    const int parsed = std::sscanf(mcVersion.c_str(), "%d.%d.%d", &major, &minor, &patch);
    if (parsed < 2 || major != 1) return 21;
    if (minor >= 21 || (minor == 20 && patch >= 5)) return 21;
    if (minor >= 18) return 17;
    if (minor == 17) return 16;
    return 8;
}

std::vector<JavaInstallInfo> DetectJavaInstallations() {
    std::vector<JavaInstallInfo> result;
    std::set<std::string> seenLower;

    auto isStrippedPath = [](const std::string& p) {
        const std::string lower = core::ToLowerAscii(p);
        return lower.find("\\starter\\jre_default\\") != std::string::npos ||
               lower.find("/starter/jre_default/") != std::string::npos;
    };

    auto addCandidate = [&](const fs::path& javaExe, int qualityTier) {
        std::error_code ec;
        if (!fs::is_regular_file(javaExe, ec)) return;
        const std::string utf8 = core::PathToUtf8(fs::weakly_canonical(javaExe, ec));
        if (utf8.empty()) return;
        const std::string key = core::ToLowerAscii(utf8);
        if (seenLower.insert(key).second) {
            std::string folder = core::PathToUtf8(javaExe.parent_path().parent_path().filename());
            if (folder.empty()) folder = "Java";
            const bool stripped = (qualityTier == 0) || isStrippedPath(utf8);
            const int effTier = stripped ? 0 : qualityTier;
            const int maj = ParseJavaMajorFromPath(utf8);
            std::string label = (maj > 0)
                ? ("Java " + std::to_string(maj) + " — " + folder)
                : folder;
            if (stripped) label += i18n::Tr(" (без zipfs)", " (no zipfs)");
            result.push_back({utf8, label, maj, effTier, stripped});
        }
    };

    auto scanParentDir = [&](const fs::path& dir, int qualityTier) {
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) return;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (entry.is_directory(ec)) {
                addCandidate(entry.path() / "bin" / "java.exe", qualityTier);
            }
        }
    };

    auto scanRecursive = [&](const fs::path& root, int maxDepth, int qualityTier) {
        std::error_code ec;
        if (!fs::is_directory(root, ec)) return;
        for (auto it = fs::recursive_directory_iterator(
                 root, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); ++it) {
            if (it.depth() >= maxDepth) {
                it.disable_recursion_pending();
            }
            if (it->is_regular_file(ec)) {
                const std::string fname = core::ToLowerAscii(core::PathToUtf8(it->path().filename()));
                const std::string parent = core::ToLowerAscii(core::PathToUtf8(it->path().parent_path().filename()));
                if (fname == "java.exe" && parent == "bin") {
                    addCandidate(it->path(), qualityTier);
                }
            }
        }
    };

    const std::string javaHome = ReadEnvVarUtf8(L"JAVA_HOME");
    if (!javaHome.empty()) {
        addCandidate(core::Utf8ToPath(javaHome) / "bin" / "java.exe", 3);
    }

    const std::string localAppData = ReadEnvVarUtf8(L"LOCALAPPDATA");
    if (!localAppData.empty()) {
        scanParentDir(core::Utf8ToPath(localAppData) / "Programs" / "Eclipse Adoptium", 3);
        scanParentDir(core::Utf8ToPath(localAppData) / "Programs" / "Java", 3);
        scanParentDir(core::Utf8ToPath(localAppData) / "Packages", 3);
    }

    const std::string appData = ReadEnvVarUtf8(L"APPDATA");
    if (!appData.empty()) {
        const fs::path ad = core::Utf8ToPath(appData);
        scanRecursive(ad / ".minecraft" / "runtime", 5, 2);
        scanRecursive(ad / "PrismLauncher" / "java", 5, 3);
        scanRecursive(ad / ".tlauncher" / "jvms", 5, 1);
        scanRecursive(ad / ".tlauncher" / "starter", 5, 0);
    }

    scanRecursive("C:\\Program Files (x86)\\Minecraft Launcher\\runtime", 5, 2);

    // Also detect auto-downloaded Eclipse Temurin runtimes inside shared/runtime
    scanRecursive(GetDefaultRootDir() / "shared" / "runtime", 5, 3);
    if (GetAppDir() != GetDefaultRootDir()) {
        scanRecursive(GetAppDir() / "shared" / "runtime", 5, 3);
    }

    scanParentDir("C:\\Program Files\\Eclipse Adoptium", 3);
    scanParentDir("C:\\Program Files\\Java", 3);
    scanParentDir("C:\\Program Files\\Microsoft", 3);
    scanParentDir("C:\\Program Files\\Zulu", 3);
    scanParentDir("C:\\Program Files\\Amazon Corretto", 3);
    scanParentDir("C:\\Program Files\\BellSoft", 3);

    std::vector<wchar_t> buf(MAX_PATH, L'\0');
    const DWORD len = SearchPathW(nullptr, L"java.exe", nullptr, static_cast<DWORD>(buf.size()), buf.data(), nullptr);
    if (len > 0 && len < buf.size()) {
        addCandidate(fs::path(std::wstring(buf.data(), len)), 3);
    }

    // Non-stripped runtimes ALWAYS beat stripped bootstrapper JREs; then higher majorVersion, then higher qualityTier
    std::stable_sort(result.begin(), result.end(), [](const JavaInstallInfo& a, const JavaInstallInfo& b) {
        if (a.isStrippedRuntime != b.isStrippedRuntime) return !a.isStrippedRuntime;
        if (a.majorVersion != b.majorVersion) return a.majorVersion > b.majorVersion;
        return a.qualityTier > b.qualityTier;
    });

    return result;
}

bool IsJavaMajorCompatible(int actualMajor, int requiredMajor) {
    if (actualMajor <= 0) return false;
    if (requiredMajor <= 8) return actualMajor == 8;
    if (requiredMajor == 17) return actualMajor == 17;
    return actualMajor >= requiredMajor;
}

std::string SelectBestJavaForInstance(const LauncherConfig& cfg,
                                      const InstanceConfig& inst,
                                      const std::vector<JavaInstallInfo>& javas) {
    if (!inst.customJavaPath.empty()) {
        return inst.customJavaPath;
    }
    const std::string current = cfg.EffectiveJavaPath(inst);
    const std::string curLower = core::ToLowerAscii(current);
    const bool currentStripped =
        curLower.find("\\starter\\jre_default\\") != std::string::npos ||
        curLower.find("/starter/jre_default/") != std::string::npos;
    const int required = RequiredJavaMajorForMc(inst.mcVersion);
    const int currentMaj = ParseJavaMajorFromPath(current);

    if (!currentStripped && IsJavaMajorCompatible(currentMaj, required)) {
        return current;
    }

    // Pick best non-stripped compatible Java (prefer exact match, then higher tier, then higher majorVersion)
    const JavaInstallInfo* best = nullptr;
    for (const auto& j : javas) {
        if (j.isStrippedRuntime || !IsJavaMajorCompatible(j.majorVersion, required)) continue;
        if (!best) {
            best = &j;
            continue;
        }
        const bool jExact = (j.majorVersion == required);
        const bool bExact = (best->majorVersion == required);
        if (jExact != bExact) {
            if (jExact) best = &j;
        } else if (j.qualityTier != best->qualityTier) {
            if (j.qualityTier > best->qualityTier) best = &j;
        } else if (j.majorVersion > best->majorVersion) {
            best = &j;
        }
    }
    if (best) return best->path;
    return current;
}

int GetTotalSystemRamMb() {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) {
        const uint64_t mb = status.ullTotalPhys / (1024ULL * 1024ULL);
        return static_cast<int>(std::clamp<uint64_t>(mb, 2048, 262144));
    }
    return 16384;
}

fs::path GetAppDir() {
    return core::GetExeDirectory();
}

fs::path GetDefaultRootDir() {
    const fs::path exeDir = core::GetExeDirectory();
    const std::string lower = core::ToLowerAscii(core::PathToUtf8(exeDir));
    const bool inProgramFiles =
        (lower.find("\\program files\\") != std::string::npos) ||
        (lower.find("\\program files (x86)\\") != std::string::npos) ||
        (lower.ends_with("\\program files")) ||
        (lower.ends_with("\\program files (x86)"));

    bool writable = false;
    if (!inProgramFiles) {
        const fs::path probe = exeDir / ".apex_write_test";
        HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            writable = true;
        }
    }

    if (inProgramFiles || !writable) {
        const std::string appData = ReadEnvVarUtf8(L"APPDATA");
        if (!appData.empty()) {
            const fs::path dataDir = core::Utf8ToPath(appData) / "ApexNativeMC";
            std::error_code ec;
            fs::create_directories(dataDir, ec);
            return dataDir;
        }
    }

    return exeDir;
}

fs::path GetConfigPath(const fs::path& rootDir) {
    return rootDir / "launcher_config.json";
}

fs::path GetSharedDir(const fs::path& rootDir) {
    return rootDir / "shared";
}

fs::path GetInstancesDir(const fs::path& rootDir) {
    return rootDir / "instances";
}

fs::path GetInstanceDir(const fs::path& rootDir, const InstanceConfig& inst) {
    return GetInstancesDir(rootDir) / core::Utf8ToPath(inst.id);
}

size_t CountInstalledMods(const fs::path& instanceDir) {
    const fs::path modsDir = instanceDir / "mods";
    std::error_code ec;
    if (!fs::is_directory(modsDir, ec)) return 0;
    size_t count = 0;
    for (const auto& entry : fs::directory_iterator(modsDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = core::ToLowerAscii(core::PathToUtf8(entry.path().extension()));
        if (ext == ".jar") {
            ++count;
        }
    }
    return count;
}

InstanceExtras CountInstanceExtras(const fs::path& instanceDir) {
    InstanceExtras ex;
    std::error_code ec;
    ex.modCount = CountInstalledMods(instanceDir);

    const fs::path cfgDir = instanceDir / "config";
    if (fs::is_directory(cfgDir, ec)) {
        for (const auto& e : fs::directory_iterator(cfgDir, ec)) {
            if (e.is_regular_file(ec) || e.is_directory(ec)) ++ex.configCount;
        }
    }
    const fs::path rpDir = instanceDir / "resourcepacks";
    if (fs::is_directory(rpDir, ec)) {
        for (const auto& e : fs::directory_iterator(rpDir, ec)) {
            if (e.is_regular_file(ec) || e.is_directory(ec)) ++ex.resourcePackCount;
        }
    }
    const fs::path savesDir = instanceDir / "saves";
    if (fs::is_directory(savesDir, ec)) {
        for (const auto& e : fs::directory_iterator(savesDir, ec)) {
            if (e.is_directory(ec)) ++ex.worldCount;
        }
    }
    return ex;
}

uint64_t CalculateDirectorySizeBytes(const fs::path& dir, std::stop_token st) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return 0;
    uint64_t total = 0;
    for (const auto& entry : fs::recursive_directory_iterator(
             dir, fs::directory_options::skip_permission_denied, ec)) {
        if (st.stop_requested()) return total;
        if (entry.is_regular_file(ec)) {
            total += entry.file_size(ec);
        }
    }
    return total;
}

} // namespace mcl::config
