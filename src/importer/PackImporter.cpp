#include "importer/PackImporter.h"
#include "core/Encoding.h"
#include "i18n/I18n.h"

#include <nlohmann/json.hpp>

#include <windows.h>

#include <algorithm>
#include <fstream>
#include <set>

namespace mcl::importer {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::string ReadEnvUtf8(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return {};
    std::wstring buf(needed, L'\0');
    DWORD len = GetEnvironmentVariableW(name, buf.data(), needed);
    if (len == 0) return {};
    buf.resize(len);
    return core::WideToUtf8(buf);
}

void FlattenArgStrings(const json& arr, std::vector<std::string>& out) {
    if (!arr.is_array()) return;
    for (const auto& item : arr) {
        if (item.is_string()) {
            out.push_back(item.get<std::string>());
        } else if (item.is_object()) {
            // Standard Mojang JSON uses "value", TLauncher JSON uses "values"
            for (const char* key : {"value", "values"}) {
                if (!item.contains(key)) continue;
                const auto& v = item[key];
                if (v.is_string()) out.push_back(v.get<std::string>());
                else if (v.is_array()) FlattenArgStrings(v, out);
            }
        }
    }
}

std::string ExtractMcVersionFromVersionId(const std::string& id) {
    // Look for "1.XX" or "1.XX.X" pattern
    for (size_t i = 0; i + 3 < id.size(); ++i) {
        if (id[i] == '1' && id[i + 1] == '.' && std::isdigit(static_cast<unsigned char>(id[i + 2]))) {
            size_t j = i + 2;
            while (j < id.size() && (std::isdigit(static_cast<unsigned char>(id[j])) || id[j] == '.')) {
                ++j;
            }
            std::string candidate = id.substr(i, j - i);
            while (!candidate.empty() && candidate.back() == '.') candidate.pop_back();
            if (candidate.size() >= 3) return candidate;
        }
    }
    return {};
}

void PopulateLoaderFromVersionJson(const fs::path& jsonPath, DetectedExternalPack& pack) {
    std::ifstream f(jsonPath);
    if (!f.is_open()) return;
    json j;
    try {
        f >> j;
    } catch (...) {
        return;
    }

    if (j.contains("inheritsFrom") && j["inheritsFrom"].is_string()) {
        const std::string inh = j["inheritsFrom"].get<std::string>();
        const std::string mc = ExtractMcVersionFromVersionId(inh);
        if (!mc.empty()) pack.mcVersion = mc;
    }

    if (j.contains("arguments") && j["arguments"].contains("game")) {
        std::vector<std::string> tokens;
        FlattenArgStrings(j["arguments"]["game"], tokens);
        for (size_t i = 0; i + 1 < tokens.size(); ++i) {
            if (tokens[i] == "--fml.mcVersion") {
                pack.mcVersion = tokens[i + 1];
            } else if (tokens[i] == "--fml.neoForgeVersion") {
                pack.loader = config::LoaderType::NeoForge;
                pack.loaderVersion = tokens[i + 1];
            } else if (tokens[i] == "--fml.forgeVersion") {
                if (pack.loader != config::LoaderType::NeoForge) {
                    pack.loader = config::LoaderType::Forge;
                    pack.loaderVersion = tokens[i + 1];
                }
            }
        }
    }

    if (j.contains("libraries") && j["libraries"].is_array()) {
        for (const auto& lib : j["libraries"]) {
            if (!lib.contains("name") || !lib["name"].is_string()) continue;
            const std::string name = lib["name"].get<std::string>();
            if (name.rfind("net.neoforged:neoforge:", 0) == 0 ||
                name.rfind("net.neoforged.fancymodloader:", 0) == 0) {
                pack.loader = config::LoaderType::NeoForge;
                if (pack.loaderVersion.empty() && name.rfind("net.neoforged:neoforge:", 0) == 0) {
                    const size_t p1 = name.find(':', 13);
                    if (p1 != std::string::npos) {
                        const size_t p2 = name.find(':', p1 + 1);
                        pack.loaderVersion = name.substr(p1 + 1, p2 == std::string::npos ? std::string::npos : p2 - p1 - 1);
                    }
                }
            } else if (name.rfind("net.minecraftforge:forge:", 0) == 0) {
                if (pack.loader != config::LoaderType::NeoForge) {
                    pack.loader = config::LoaderType::Forge;
                    if (pack.loaderVersion.empty()) {
                        const size_t dash = name.find('-');
                        if (dash != std::string::npos) {
                            pack.loaderVersion = name.substr(dash + 1);
                            const size_t colon = pack.loaderVersion.find(':');
                            if (colon != std::string::npos) pack.loaderVersion.resize(colon);
                        }
                    }
                }
            }
        }
    }

    if (pack.mcVersion.empty() && j.contains("id") && j["id"].is_string()) {
        const std::string mc = ExtractMcVersionFromVersionId(j["id"].get<std::string>());
        if (!mc.empty()) pack.mcVersion = mc;
    }
}

void PopulateFromTLauncherAdditional(const fs::path& additionalPath, DetectedExternalPack& pack) {
    std::ifstream f(additionalPath);
    if (!f.is_open()) return;
    json j;
    try {
        f >> j;
    } catch (...) {
        return;
    }
    if (j.contains("additionalFiles") && j["additionalFiles"].is_array()) {
        for (const auto& item : j["additionalFiles"]) {
            if (!item.contains("path") || !item["path"].is_string()) continue;
            const std::string p = item["path"].get<std::string>();
            const auto pos = p.find("libraries/net/minecraft/client/");
            if (pos != std::string::npos) {
                const std::string rest = p.substr(pos + 31);
                const std::string mc = ExtractMcVersionFromVersionId(rest);
                if (!mc.empty() && pack.mcVersion.empty()) {
                    pack.mcVersion = mc;
                }
            }
        }
    }
}

void FillDirFlags(DetectedExternalPack& pack) {
    std::error_code ec;
    pack.modCount = config::CountInstalledMods(pack.sourceDir);
    pack.hasConfig = fs::is_directory(pack.sourceDir / "config", ec);
    pack.hasResourcePacks = fs::is_directory(pack.sourceDir / "resourcepacks", ec);
    pack.hasSaves = fs::is_directory(pack.sourceDir / "saves", ec);
}

std::optional<DetectedExternalPack> InspectPrismInstance(const fs::path& instDir) {
    std::error_code ec;
    const fs::path cfgPath = instDir / "instance.cfg";
    const fs::path mmcPath = instDir / "mmc-pack.json";
    if (!fs::is_regular_file(cfgPath, ec) && !fs::is_regular_file(mmcPath, ec)) {
        return std::nullopt;
    }

    fs::path gameDir = instDir / ".minecraft";
    if (!fs::is_directory(gameDir, ec)) {
        gameDir = instDir / "minecraft";
    }
    if (!fs::is_directory(gameDir, ec)) {
        return std::nullopt;
    }

    DetectedExternalPack pack;
    pack.sourceLauncher = "Prism Launcher";
    pack.name = core::PathToUtf8(instDir.filename());
    pack.sourceDir = gameDir;
    pack.mcVersion = "1.21.1";

    if (fs::is_regular_file(cfgPath, ec)) {
        std::ifstream cf(cfgPath);
        std::string line;
        while (std::getline(cf, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind("name=", 0) == 0) {
                const std::string nm = core::Trim(line.substr(5));
                if (!nm.empty()) pack.name = nm;
                break;
            }
        }
        if (auto preset = ParsePrismCfg(cfgPath, pack.name)) {
            pack.jvmArgs = preset->jvmArgs;
            pack.ramMb = preset->ramMb;
        }
    }

    if (fs::is_regular_file(mmcPath, ec)) {
        std::ifstream mf(mmcPath);
        try {
            json j;
            mf >> j;
            if (j.contains("components") && j["components"].is_array()) {
                for (const auto& c : j["components"]) {
                    const std::string uid = c.value("uid", "");
                    const std::string ver = c.value("version", "");
                    if (uid == "net.minecraft" && !ver.empty()) {
                        pack.mcVersion = ver;
                    } else if (uid == "net.neoforged" && !ver.empty()) {
                        pack.loader = config::LoaderType::NeoForge;
                        pack.loaderVersion = ver;
                    } else if (uid == "net.minecraftforge" && !ver.empty()) {
                        pack.loader = config::LoaderType::Forge;
                        pack.loaderVersion = ver;
                    }
                }
            }
        } catch (...) {
        }
    }

    FillDirFlags(pack);
    return pack;
}

std::optional<DetectedExternalPack> InspectTLauncherVersion(const fs::path& verDir) {
    std::error_code ec;
    if (!fs::is_directory(verDir, ec)) return std::nullopt;

    const std::string folderName = core::PathToUtf8(verDir.filename());
    const fs::path modsDir = verDir / "mods";
    const fs::path configDir = verDir / "config";
    const fs::path savesDir = verDir / "saves";
    const fs::path verJson = verDir / core::Utf8ToPath(folderName + ".json");
    const fs::path tlAdd = verDir / "TLauncherAdditional.json";

    const bool hasContent = fs::is_directory(modsDir, ec) ||
                            fs::is_directory(configDir, ec) ||
                            fs::is_directory(savesDir, ec);
    if (!hasContent) return std::nullopt;

    DetectedExternalPack pack;
    pack.sourceLauncher = fs::is_regular_file(tlAdd, ec) ? "TLauncher" : i18n::Tr("Папка", "Folder");
    pack.name = folderName;
    pack.sourceDir = verDir;
    pack.mcVersion.clear();

    if (fs::is_regular_file(verJson, ec)) {
        PopulateLoaderFromVersionJson(verJson, pack);
    }
    if (fs::is_regular_file(tlAdd, ec)) {
        PopulateFromTLauncherAdditional(tlAdd, pack);
    }
    if (pack.mcVersion.empty()) {
        const std::string fromName = ExtractMcVersionFromVersionId(folderName);
        pack.mcVersion = fromName.empty() ? "1.21.1" : fromName;
    }

    if (pack.sourceLauncher == "TLauncher") {
        const std::string appData = ReadEnvUtf8(L"APPDATA");
        if (!appData.empty()) {
            const fs::path tlProps = core::Utf8ToPath(appData) / ".tlauncher" / "tlauncher-2.0.properties";
            if (auto preset = ParseTLauncherProperties(tlProps)) {
                pack.jvmArgs = preset->jvmArgs;
                pack.ramMb = preset->ramMb;
            }
        }
    }

    FillDirFlags(pack);
    return pack;
}

void AppendUtf8Codepoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

int HexDigitValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

} // namespace

std::string UnescapeJavaProperties(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            const char next = raw[i + 1];
            if (next == 'u' && i + 5 < raw.size()) {
                uint32_t cp = 0;
                bool ok = true;
                for (int k = 0; k < 4; ++k) {
                    const int d = HexDigitValue(raw[i + 2 + k]);
                    if (d < 0) { ok = false; break; }
                    cp = (cp << 4) | static_cast<uint32_t>(d);
                }
                if (ok) {
                    AppendUtf8Codepoint(out, cp);
                    i += 5;
                    continue;
                }
            }
            ++i;
            switch (next) {
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'f':  out.push_back('\f'); break;
                case '\\': out.push_back('\\'); break;
                case ':':  out.push_back(':'); break;
                case '=':  out.push_back('='); break;
                case ' ':  out.push_back(' '); break;
                default:   out.push_back(next); break;
            }
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

std::optional<ExternalJvmPreset> ParseTLauncherProperties(const fs::path& propPath,
                                                          std::string* outNick) {
    std::ifstream in(propPath);
    if (!in.is_open()) return std::nullopt;

    std::string jvmArgs;
    std::string nick;
    int ram3 = 0, ram2 = 0, ram1 = 0, ram0 = 0;

    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string trimmed = core::Trim(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == '!') continue;
        const size_t eq = trimmed.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = core::Trim(trimmed.substr(0, eq));
        const std::string val = UnescapeJavaProperties(core::Trim(trimmed.substr(eq + 1)));

        if (key == "minecraft.args") {
            jvmArgs = core::Trim(val);
        } else if (key == "minecraft.memory.ram3") {
            ram3 = std::atoi(val.c_str());
        } else if (key == "minecraft.memory.ram2") {
            ram2 = std::atoi(val.c_str());
        } else if (key == "minecraft.memory.ram") {
            ram1 = std::atoi(val.c_str());
        } else if (key == "minecraft.memory") {
            ram0 = std::atoi(val.c_str());
        } else if (key == "login.account") {
            nick = core::Trim(val);
        }
    }

    if (outNick && !nick.empty()) {
        *outNick = nick;
    }

    const int bestRam = (ram3 > 0) ? ram3 : ((ram2 > 0) ? ram2 : ((ram1 > 0) ? ram1 : ram0));
    if (jvmArgs.empty() && bestRam <= 0) {
        return std::nullopt;
    }

    ExternalJvmPreset preset;
    preset.sourceLabel = i18n::Tr("TLauncher (общие настройки)", "TLauncher (global settings)");
    preset.jvmArgs = jvmArgs;
    preset.ramMb = bestRam > 0 ? bestRam : 0;
    return preset;
}

std::vector<ExternalProfileSuggestion> ParseTLauncherProfiles(const fs::path& jsonPath) {
    std::vector<ExternalProfileSuggestion> out;
    std::ifstream in(jsonPath);
    if (!in.is_open()) return out;

    json j;
    try { in >> j; } catch (...) { return out; }
    if (!j.contains("accounts") || !j["accounts"].is_object()) return out;

    const auto& accounts = j["accounts"];
    const std::string selectedKey = j.value("selectedAccount", "");

    auto extractNick = [](const json& acc) -> std::string {
        if (!acc.is_object()) return {};
        const std::string dn = core::Trim(acc.value("displayName", ""));
        if (!dn.empty()) return dn;
        return core::Trim(acc.value("username", ""));
    };
    auto extractUuid = [](const json& acc) -> std::string {
        if (!acc.is_object()) return {};
        return config::NormalizeUuidString(acc.value("uuid", ""));
    };

    std::set<std::string> seenLower;
    auto pushUnique = [&](const std::string& nick, const std::string& uuid) {
        if (nick.empty()) return;
        const std::string k = core::ToLowerAscii(nick);
        if (seenLower.insert(k).second) {
            out.push_back({"TLauncher", nick, uuid});
        }
    };

    if (!selectedKey.empty() && accounts.contains(selectedKey)) {
        pushUnique(extractNick(accounts[selectedKey]), extractUuid(accounts[selectedKey]));
    }
    for (auto it = accounts.begin(); it != accounts.end(); ++it) {
        pushUnique(extractNick(it.value()), extractUuid(it.value()));
    }
    return out;
}

std::vector<ExternalProfileSuggestion> ParsePrismAccounts(const fs::path& jsonPath) {
    std::vector<ExternalProfileSuggestion> out;
    std::ifstream in(jsonPath);
    if (!in.is_open()) return out;

    json j;
    try { in >> j; } catch (...) { return out; }
    if (!j.contains("accounts") || !j["accounts"].is_array()) return out;

    auto extractNick = [](const json& acc) -> std::string {
        if (!acc.is_object()) return {};
        if (acc.contains("profile") && acc["profile"].is_object()) {
            const std::string name = core::Trim(acc["profile"].value("name", ""));
            if (!name.empty()) return name;
        }
        if (acc.contains("ygg") && acc["ygg"].is_object() &&
            acc["ygg"].contains("extra") && acc["ygg"]["extra"].is_object()) {
            const std::string un = core::Trim(acc["ygg"]["extra"].value("userName", ""));
            if (!un.empty()) return un;
        }
        return {};
    };
    auto extractUuid = [](const json& acc) -> std::string {
        if (!acc.is_object()) return {};
        if (acc.contains("profile") && acc["profile"].is_object()) {
            const std::string id = config::NormalizeUuidString(acc["profile"].value("id", ""));
            if (!id.empty()) return id;
        }
        return {};
    };

    std::set<std::string> seenLower;
    auto pushUnique = [&](const std::string& nick, const std::string& uuid) {
        if (nick.empty()) return;
        const std::string k = core::ToLowerAscii(nick);
        if (seenLower.insert(k).second) {
            out.push_back({"Prism Launcher", nick, uuid});
        }
    };

    for (const auto& acc : j["accounts"]) {
        if (acc.is_object() && acc.value("active", false)) {
            pushUnique(extractNick(acc), extractUuid(acc));
        }
    }
    for (const auto& acc : j["accounts"]) {
        pushUnique(extractNick(acc), extractUuid(acc));
    }
    return out;
}

std::optional<ExternalJvmPreset> ParsePrismCfg(const fs::path& cfgPath,
                                               const std::string& sourceLabel) {
    std::ifstream in(cfgPath);
    if (!in.is_open()) return std::nullopt;

    std::string jvmArgs;
    int maxMemMb = 0;
    bool hasOverrideJavaArgs = false;
    bool overrideJavaArgs = true;

    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = core::Trim(line.substr(0, eq));
        const std::string val = core::Trim(line.substr(eq + 1));

        if (key == "JvmArgs") {
            jvmArgs = val;
        } else if (key == "MaxMemAlloc") {
            maxMemMb = std::atoi(val.c_str());
        } else if (key == "OverrideJavaArgs") {
            hasOverrideJavaArgs = true;
            overrideJavaArgs = (core::ToLowerAscii(val) == "true");
        }
    }

    if (hasOverrideJavaArgs && !overrideJavaArgs) {
        jvmArgs.clear();
    }
    if (jvmArgs.empty() && maxMemMb <= 0) {
        return std::nullopt;
    }

    ExternalJvmPreset preset;
    preset.sourceLabel = sourceLabel;
    preset.jvmArgs = jvmArgs;
    preset.ramMb = maxMemMb > 0 ? maxMemMb : 0;
    return preset;
}

std::vector<ExternalProfileSuggestion> ParseOfficialLauncherAccounts(const fs::path& jsonPath) {
    std::vector<ExternalProfileSuggestion> out;
    std::ifstream in(jsonPath);
    if (!in.is_open()) return out;

    json j;
    try { in >> j; } catch (...) { return out; }
    if (!j.contains("accounts") || !j["accounts"].is_object()) return out;

    std::set<std::string> seenLower;
    for (auto it = j["accounts"].begin(); it != j["accounts"].end(); ++it) {
        const auto& acc = it.value();
        if (!acc.is_object()) continue;
        if (acc.contains("minecraftProfile") && acc["minecraftProfile"].is_object()) {
            const std::string name = core::Trim(acc["minecraftProfile"].value("name", ""));
            const std::string uuid = config::NormalizeUuidString(acc["minecraftProfile"].value("id", ""));
            if (!name.empty()) {
                const std::string k = core::ToLowerAscii(name);
                if (seenLower.insert(k).second) {
                    out.push_back({"Minecraft Launcher", name, uuid});
                }
            }
        }
    }
    return out;
}

std::vector<ExternalJvmPreset> ParseOfficialLauncherProfiles(const fs::path& jsonPath) {
    std::vector<ExternalJvmPreset> out;
    std::ifstream in(jsonPath);
    if (!in.is_open()) return out;

    json j;
    try { in >> j; } catch (...) { return out; }
    if (!j.contains("profiles") || !j["profiles"].is_object()) return out;

    for (auto it = j["profiles"].begin(); it != j["profiles"].end(); ++it) {
        const auto& p = it.value();
        if (!p.is_object()) continue;
        const std::string args = core::Trim(p.value("javaArgs", ""));
        if (args.empty()) continue;
        std::string pname = core::Trim(p.value("name", ""));
        if (pname.empty()) pname = core::Trim(p.value("lastVersionId", it.key()));
        out.push_back({"Minecraft Launcher — " + pname, args, 0});
    }
    return out;
}

std::vector<ExternalProfileSuggestion> DetectExternalNicknames() {
    std::vector<ExternalProfileSuggestion> results;
    std::set<std::string> seenPairLower;

    auto add = [&](const std::vector<ExternalProfileSuggestion>& list) {
        for (const auto& item : list) {
            if (item.nickname.empty()) continue;
            const std::string key = core::ToLowerAscii(item.launcherName + "|" + item.nickname);
            if (seenPairLower.insert(key).second) {
                results.push_back(item);
            }
        }
    };

    const std::string appData = ReadEnvUtf8(L"APPDATA");
    const std::string localAppData = ReadEnvUtf8(L"LOCALAPPDATA");
    std::error_code ec;

    if (!appData.empty()) {
        const fs::path ad = core::Utf8ToPath(appData);
        const fs::path tlProf = ad / ".minecraft" / "TlauncherProfiles.json";
        if (fs::is_regular_file(tlProf, ec)) add(ParseTLauncherProfiles(tlProf));

        const fs::path tlProps = ad / ".tlauncher" / "tlauncher-2.0.properties";
        if (fs::is_regular_file(tlProps, ec)) {
            std::string nick;
            (void)ParseTLauncherProperties(tlProps, &nick);
            if (!nick.empty()) add({{"TLauncher", nick, ""}});
        }

        const fs::path prismAcc = ad / "PrismLauncher" / "accounts.json";
        if (fs::is_regular_file(prismAcc, ec)) add(ParsePrismAccounts(prismAcc));

        const fs::path mcAcc = ad / ".minecraft" / "launcher_accounts.json";
        if (fs::is_regular_file(mcAcc, ec)) add(ParseOfficialLauncherAccounts(mcAcc));
    }

    if (!localAppData.empty()) {
        const fs::path prismAcc = core::Utf8ToPath(localAppData) / "PrismLauncher" / "accounts.json";
        if (fs::is_regular_file(prismAcc, ec)) add(ParsePrismAccounts(prismAcc));
    }

    return results;
}

bool HasRiskyJvmArgs(std::string_view jvmArgs) {
    const std::string lower = core::ToLowerAscii(jvmArgs);
    return (lower.find("usezgc") != std::string::npos &&
            lower.find("alwayspretouch") != std::string::npos) ||
           lower.find("usezgc") != std::string::npos;
}

std::vector<ExternalJvmPreset> DetectExternalJvmPresets() {
    std::vector<ExternalJvmPreset> results;
    std::set<std::string> seenLower;

    auto push = [&](std::optional<ExternalJvmPreset> opt) {
        if (!opt.has_value()) return;
        const std::string key = core::ToLowerAscii(opt->sourceLabel + "|" + opt->jvmArgs + "|" + std::to_string(opt->ramMb));
        if (seenLower.insert(key).second) {
            results.push_back(std::move(*opt));
        }
    };

    auto scanPrismDir = [&](const fs::path& prismRoot) {
        std::error_code ec;
        const fs::path globalCfg = prismRoot / "prismlauncher.cfg";
        if (fs::is_regular_file(globalCfg, ec)) {
            push(ParsePrismCfg(globalCfg, i18n::Tr("Prism Launcher (общие настройки)", "Prism Launcher (global settings)")));
        }
        const fs::path instRoot = prismRoot / "instances";
        if (!fs::is_directory(instRoot, ec)) return;
        for (const auto& entry : fs::directory_iterator(instRoot, ec)) {
            if (!entry.is_directory(ec)) continue;
            const fs::path cfgPath = entry.path() / "instance.cfg";
            if (!fs::is_regular_file(cfgPath, ec)) continue;
            std::string instName = core::PathToUtf8(entry.path().filename());
            {
                std::ifstream cf(cfgPath);
                std::string line;
                while (std::getline(cf, line)) {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.rfind("name=", 0) == 0) {
                        const std::string nm = core::Trim(line.substr(5));
                        if (!nm.empty()) instName = nm;
                        break;
                    }
                }
            }
            push(ParsePrismCfg(cfgPath, "Prism Launcher — " + instName));
        }
    };

    const std::string appData = ReadEnvUtf8(L"APPDATA");
    const std::string localAppData = ReadEnvUtf8(L"LOCALAPPDATA");
    std::error_code ec;

    if (!appData.empty()) {
        const fs::path ad = core::Utf8ToPath(appData);
        const fs::path tlProps = ad / ".tlauncher" / "tlauncher-2.0.properties";
        if (fs::is_regular_file(tlProps, ec)) {
            push(ParseTLauncherProperties(tlProps));
        }

        scanPrismDir(ad / "PrismLauncher");

        const fs::path mcProfiles = ad / ".minecraft" / "launcher_profiles.json";
        if (fs::is_regular_file(mcProfiles, ec)) {
            for (auto& p : ParseOfficialLauncherProfiles(mcProfiles)) {
                push(std::move(p));
            }
        }
    }

    if (!localAppData.empty()) {
        scanPrismDir(core::Utf8ToPath(localAppData) / "PrismLauncher");
    }

    return results;
}

std::optional<DetectedExternalPack> InspectExternalFolder(const fs::path& folder) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return std::nullopt;

    if (auto prism = InspectPrismInstance(folder)) {
        return prism;
    }
    if (auto tl = InspectTLauncherVersion(folder)) {
        return tl;
    }

    // Fallback: plain .minecraft directory with mods/config/saves
    DetectedExternalPack pack;
    pack.sourceLauncher = i18n::Tr("Папка", "Folder");
    pack.name = core::PathToUtf8(folder.filename());
    pack.sourceDir = folder;
    pack.mcVersion = ExtractMcVersionFromVersionId(pack.name);
    if (pack.mcVersion.empty()) pack.mcVersion = "1.21.1";
    FillDirFlags(pack);
    if (pack.modCount == 0 && !pack.hasConfig && !pack.hasResourcePacks && !pack.hasSaves) {
        return std::nullopt;
    }
    return pack;
}

std::vector<DetectedExternalPack> ScanExternalLaunchers() {
    std::vector<DetectedExternalPack> results;
    std::set<std::string> seenLower;

    auto addPack = [&](std::optional<DetectedExternalPack> opt) {
        if (!opt.has_value()) return;
        std::error_code ec;
        const std::string key = core::ToLowerAscii(core::PathToUtf8(fs::weakly_canonical(opt->sourceDir, ec)));
        if (!key.empty() && seenLower.insert(key).second) {
            results.push_back(std::move(*opt));
        }
    };

    const std::string appData = ReadEnvUtf8(L"APPDATA");
    const std::string localAppData = ReadEnvUtf8(L"LOCALAPPDATA");
    std::error_code ec;

    if (!appData.empty()) {
        const fs::path mcDir = core::Utf8ToPath(appData) / ".minecraft";
        const fs::path versionsDir = mcDir / "versions";
        if (fs::is_directory(versionsDir, ec)) {
            for (const auto& entry : fs::directory_iterator(versionsDir, ec)) {
                if (entry.is_directory(ec)) {
                    addPack(InspectTLauncherVersion(entry.path()));
                }
            }
        }
        // Check root .minecraft if it has mods
        if (config::CountInstalledMods(mcDir) > 0) {
            DetectedExternalPack rootPack;
            rootPack.sourceLauncher = "TLauncher";
            rootPack.name = "Minecraft (.minecraft)";
            rootPack.sourceDir = mcDir;
            rootPack.mcVersion = "1.21.1";
            FillDirFlags(rootPack);
            addPack(std::move(rootPack));
        }

        const fs::path prismInst = core::Utf8ToPath(appData) / "PrismLauncher" / "instances";
        if (fs::is_directory(prismInst, ec)) {
            for (const auto& entry : fs::directory_iterator(prismInst, ec)) {
                if (entry.is_directory(ec)) {
                    addPack(InspectPrismInstance(entry.path()));
                }
            }
        }
    }

    if (!localAppData.empty()) {
        const fs::path prismInst = core::Utf8ToPath(localAppData) / "PrismLauncher" / "instances";
        if (fs::is_directory(prismInst, ec)) {
            for (const auto& entry : fs::directory_iterator(prismInst, ec)) {
                if (entry.is_directory(ec)) {
                    addPack(InspectPrismInstance(entry.path()));
                }
            }
        }
    }

    return results;
}

ImportResult ImportExternalPack(const DetectedExternalPack& pack,
                                const fs::path& destInstanceDir,
                                bool includeSaves,
                                bool includeUserSettings,
                                ImportProgressFn progressCb,
                                std::stop_token st) {
    ImportResult res;
    std::error_code ec;
    fs::create_directories(destInstanceDir, ec);
    if (ec) {
        res.error = std::string(i18n::Tr("Не удалось создать папку сборки: ", "Failed to create instance folder: ")) + ec.message();
        return res;
    }

    // Modpack content directories (always imported if present)
    std::vector<std::string> dirsToCopy = {
        "mods", "config", "resourcepacks", "defaultconfigs",
        "kubejs", "tacz", "patchouli_books", "moonlight-global-datapacks"
    };
    // Personal player directories (imported when includeUserSettings is enabled)
    if (includeUserSettings) {
        dirsToCopy.push_back("shaderpacks");
        dirsToCopy.push_back("journeymap");
        dirsToCopy.push_back("xaero");
        dirsToCopy.push_back("schematics");
        dirsToCopy.push_back("blueprints");
        dirsToCopy.push_back("screenshots");
    }
    if (includeSaves) {
        dirsToCopy.push_back("saves");
    }

    // Gather all files first for accurate progress
    struct CopyItem {
        fs::path src;
        fs::path dst;
    };
    std::vector<CopyItem> items;
    if (includeUserSettings) {
        static const char* const kUserFiles[] = {
            "options.txt", "optionsof.txt", "optionsshaders.txt",
            "servers.dat", "hotbar.nbt", "command_history.txt",
            "emi.json", "ponders_watched.json", "patchouli_data.json",
            "WaypointData.dat"
        };
        for (const char* fname : kUserFiles) {
            const fs::path srcFile = pack.sourceDir / fname;
            if (fs::is_regular_file(srcFile, ec)) {
                items.push_back({srcFile, destInstanceDir / fname});
            }
        }
    }
    for (const auto& d : dirsToCopy) {
        const fs::path srcDir = pack.sourceDir / d;
        if (!fs::is_directory(srcDir, ec)) continue;
        for (const auto& entry : fs::recursive_directory_iterator(srcDir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const fs::path rel = fs::relative(entry.path(), pack.sourceDir, ec);
            if (ec) continue;
            items.push_back({entry.path(), destInstanceDir / rel});
        }
    }

    for (size_t i = 0; i < items.size(); ++i) {
        if (st.stop_requested()) {
            res.error = i18n::Tr("Импорт отменён", "Import canceled");
            return res;
        }
        if (progressCb) {
            const float p = static_cast<float>(i) / static_cast<float>(std::max<size_t>(1, items.size()));
            progressCb(p, std::string(i18n::Tr("Копирование: ", "Copying: ")) + core::PathToUtf8(items[i].src.filename()));
        }
        fs::create_directories(items[i].dst.parent_path(), ec);
        fs::copy_file(items[i].src, items[i].dst, fs::copy_options::overwrite_existing, ec);
        if (!ec) {
            ++res.filesCopied;
        }
    }

    res.ok = true;
    if (progressCb) progressCb(1.0f, i18n::Tr("Импорт завершён", "Import complete"));
    return res;
}

} // namespace mcl::importer
