#include "config/Config.h"
#include "core/Crypto.h"
#include "core/Encoding.h"
#include "core/HttpClient.h"
#include "core/Logger.h"
#include "discord/DiscordRPC.h"
#include "exporter/PackExporter.h"
#include "i18n/I18n.h"
#include "importer/PackImporter.h"
#include "launcher/GameLauncher.h"
#include "net/PackShareServer.h"
#include "stats/CrashAnalyzer.h"
#include "stats/StatsTracker.h"
#include "sync/SyncManager.h"
#include "updater/AutoUpdater.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

namespace fs = std::filesystem;
using json = nlohmann::json;

static int g_failures = 0;

#define CHECK(cond)                                                                         \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " -> " #cond << "\n";  \
            ++g_failures;                                                                   \
        }                                                                                   \
    } while (0)

static void WriteTextFile(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

static std::string ReadTextFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

static void TestCryptoAndEncoding() {
    const std::string hello = "hello";
    const auto span = std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(hello.data()), hello.size());
    CHECK(mcl::core::crypto::Sha1Bytes(span) == "aaf4c61ddcc5e8a2dabede0f3b482cd9aea9434d");
    CHECK(mcl::core::crypto::Sha256Bytes(span) == "2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824");
    CHECK(mcl::core::crypto::OfflineUuid("Notch") == "b50ad385-829d-3141-a216-7e7d7539ba7f");
    CHECK(mcl::core::TruncateUtf8("Модовая я/спринт сборка", 9) == "Модовая я…");
    CHECK(mcl::core::TruncateUtf8("Коротко", 20) == "Коротко");
}

static void TestConfigRoundTrip() {
    const fs::path cfgPath = fs::temp_directory_path() / "mcl_test_config_v3.json";
    fs::remove(cfgPath);

    mcl::config::LauncherConfig cfg;
    cfg.playerName = "SteveRu";
    cfg.defaultRamMb = 6144;
    cfg.themeId = "go_beyond";
    cfg.updateManifestUrl = "http://100.64.0.10:8080/updates/update_manifest.json";

    mcl::config::InstanceConfig loc;
    loc.id = "Моя_Сборка";
    loc.name = "Моя Сборка";
    loc.mcVersion = "1.21.1";
    loc.loader = mcl::config::LoaderType::NeoForge;
    loc.loaderVersion = "21.1.241";
    cfg.instances.push_back(loc);
    cfg.selectedInstanceId = loc.id;

    CHECK(mcl::config::SaveConfig(cfgPath, cfg));
    const auto loaded = mcl::config::LoadConfig(cfgPath);
    CHECK(loaded.playerName == "SteveRu");
    CHECK(loaded.themeId == "go_beyond");
    CHECK(loaded.instances.size() == 1);
    CHECK(loaded.instances[0].loader == mcl::config::LoaderType::NeoForge);
    CHECK(loaded.instances[0].loaderVersion == "21.1.241");

    // Legacy theme_style + theme_mode backward compat
    WriteTextFile(cfgPath, R"({"theme_style":"industrial","theme_mode":"light"})");
    const auto legacy = mcl::config::LoadConfig(cfgPath);
    CHECK(legacy.themeId == "industrial_light");

    fs::remove(cfgPath);
}

static void TestSyncAndExport() {
    CHECK(mcl::sync::IsProtectedPath("saves/World/level.dat"));
    CHECK(mcl::sync::IsProtectedPath("options.txt"));
    CHECK(!mcl::core::IsSafeRelativePath("../evil.jar"));

    const fs::path base = fs::temp_directory_path() / "mcl_test_exp_v3";
    fs::remove_all(base);
    const fs::path instDir = base / "inst";
    WriteTextFile(instDir / "mods" / "create.jar", "CREATE");
    WriteTextFile(instDir / "mods" / "oculus.jar", "OCULUS");
    WriteTextFile(instDir / "config" / "cfg.toml", "k=v\n");
    WriteTextFile(instDir / "saves" / "W" / "level.dat", "SAVE");

    mcl::config::InstanceConfig inst;
    inst.name = "Test";
    inst.mcVersion = "1.21.1";
    inst.loader = mcl::config::LoaderType::NeoForge;
    inst.loaderVersion = "21.1.241";

    const auto cres = mcl::exporter::ExportClientPack(inst, instDir, {base / "c", "http://100.64.0.1:8080/p", "0.7.1"});
    CHECK(cres.ok && cres.filesExported == 3 && !fs::exists(base / "c" / "saves"));

    auto mods = mcl::exporter::ScanInstanceModsForServer(instDir);
    const auto sres = mcl::exporter::ExportServerPack(inst, instDir, {base / "s", 4, 8, true, mods});
    CHECK(sres.ok && fs::exists(base / "s" / "mods" / "create.jar") && !fs::exists(base / "s" / "mods" / "oculus.jar"));
    CHECK(ReadTextFile(sres.startScriptPath).find('\r') == std::string::npos);

    fs::remove_all(base);
}

static void TestStatsAndFunFacts() {
    const fs::path instDir = fs::temp_directory_path() / "mcl_test_stats_v3";
    fs::remove_all(instDir);
    fs::create_directories(instDir);

    const auto t0 = fs::file_time_type::clock::now();
    CHECK(!mcl::stats::RecordSessionResult(instDir, 3600, 0, t0));
    CHECK(mcl::stats::RecordSessionResult(instDir, 900, 1, t0));

    const auto st = mcl::stats::LoadInstanceStats(instDir);
    CHECK(st.totalPlaytimeSeconds == 4500);
    CHECK(st.recentSessions.size() == 2);

    WriteTextFile(instDir / "saves" / mcl::core::Utf8ToPath("МойМир") / "level.dat", "NBT");
    const std::string statsJson = R"({
        "stats": {
            "minecraft:custom": {
                "minecraft:play_time": 144000,
                "minecraft:open_chest": 42,
                "minecraft:walk_one_cm": 150000,
                "minecraft:aviate_one_cm": 90000,
                "minecraft:swim_one_cm": 25000,
                "minecraft:climb_one_cm": 5000,
                "minecraft:horse_one_cm": 12000,
                "minecraft:minecart_one_cm": 8000,
                "minecraft:fall_one_cm": 15000,
                "minecraft:sneak_time": 4000,
                "minecraft:deaths": 3,
                "minecraft:time_since_death": 36000,
                "minecraft:time_since_rest": 50000,
                "minecraft:jump": 999,
                "minecraft:mob_kills": 17,
                "minecraft:damage_dealt": 500,
                "minecraft:damage_taken": 120,
                "minecraft:damage_blocked_by_shield": 80,
                "minecraft:traded_with_villager": 15,
                "minecraft:sleep_in_bed": 8,
                "minecraft:enchant_item": 4,
                "minecraft:interact_with_crafting_table": 20,
                "minecraft:animals_bred": 6,
                "minecraft:fish_caught": 5,
                "minecraft:raid_win": 1,
                "minecraft:leave_game": 7
            },
            "minecraft:mined": { "minecraft:stone": 100, "minecraft:dirt": 50, "minecraft:sand": 10, "minecraft:gravel": 5, "minecraft:oak_log": 20 },
            "minecraft:used": { "minecraft:diamond_pickaxe": 300 },
            "minecraft:killed": { "minecraft:zombie": 10, "minecraft:skeleton": 7, "minecraft:creeper": 3 },
            "minecraft:crafted": { "minecraft:torch": 64 },
            "minecraft:picked_up": { "minecraft:cobblestone": 200 },
            "minecraft:dropped": { "minecraft:dirt": 30 },
            "minecraft:broken": { "minecraft:stone_pickaxe": 2 }
        }
    })";
    WriteTextFile(instDir / "saves" / mcl::core::Utf8ToPath("МойМир") / "stats" / "uuid-1.json", statsJson);

    const auto tel = mcl::stats::ParseLatestWorldTelemetry(instDir);
    CHECK(tel.hasWorld && tel.hasStats);
    const auto facts = mcl::stats::GenerateFunFacts(st, tel, 45, 500 * 1024 * 1024, false);
    CHECK(facts.size() >= 25);
    CHECK(!facts[0].highlight.empty() && !facts[0].detail.empty());

    fs::remove_all(instDir);
}

static void TestPackImporterRealTLauncherFormat() {
    const fs::path base = fs::temp_directory_path() / "mcl_test_imp_v3";
    fs::remove_all(base);

    // Exact TLauncher format: "values": ["--fml.neoForgeVersion"] followed by "values": ["21.1.241"]
    const fs::path tlDir = base / "ModpackTL";
    WriteTextFile(tlDir / "mods" / "create.jar", "MOD");
    WriteTextFile(tlDir / "TLauncherAdditional.json", R"({"additionalFiles":[]})");
    WriteTextFile(tlDir / "ModpackTL.json", R"({
        "id": "ModpackTL",
        "arguments": {
            "game": [
                { "values": ["--fml.neoForgeVersion"], "rules": [] },
                { "values": ["21.1.241"], "rules": [] },
                { "values": ["--fml.mcVersion"], "rules": [] },
                { "values": ["1.21.1"], "rules": [] }
            ]
        },
        "libraries": [
            { "name": "net.neoforged.fancymodloader:loader:4.0.43" }
        ]
    })");

    const auto pack = mcl::importer::InspectExternalFolder(tlDir);
    CHECK(pack.has_value());
    CHECK(pack->sourceLauncher == "TLauncher");
    CHECK(pack->loader == mcl::config::LoaderType::NeoForge);
    CHECK(pack->mcVersion == "1.21.1");
    CHECK(pack->loaderVersion == "21.1.241");

    fs::remove_all(base);
}

static void TestUpdaterAndDiscord() {
    CHECK(mcl::updater::CompareSemVer("0.7.1-pre", "0.7.1") < 0);
    CHECK(mcl::updater::CompareSemVer("0.7.1-pre", "0.7.1-pre") == 0);
    CHECK(mcl::updater::CompareSemVer("0.7.1", "0.7.2-pre") < 0);
    CHECK(mcl::updater::CompareSemVer("0.7.1-pre", "0.8.0") < 0);

    mcl::discord::Activity act{"Играет", "NeoForge 1.21.1", 1700000000, "apex_logo", "Apex Native MC"};
    const json j = json::parse(mcl::discord::BuildSetActivityJson(1, act, 1));
    CHECK(j["args"]["activity"]["assets"]["large_image"] == "apex_logo");
    CHECK(mcl::discord::IsReadyDispatchFrame(R"({"cmd":"DISPATCH","evt":"READY","data":{}})"));
    CHECK(!mcl::discord::IsReadyDispatchFrame(R"({"cmd":"SET_ACTIVITY","data":{},"evt":null,"nonce":"1"})"));
    CHECK(!mcl::discord::IsReadyDispatchFrame(R"({"cmd":"SET_ACTIVITY"})"));
    CHECK(!mcl::discord::IsReadyDispatchFrame("invalid{"));
}

static void TestCrashAnalyzer() {
    const auto oom = mcl::stats::AnalyzeCrashText("java.lang.OutOfMemoryError: Java heap space\n", "", 1);
    CHECK(oom.title.find("памяти") != std::string::npos);

    const auto javaVer = mcl::stats::AnalyzeCrashText(
        "java.lang.UnsupportedClassVersionError: compiled by a more recent version of the Java Runtime\n", "", 1);
    CHECK(javaVer.title.find("Java") != std::string::npos);

    const auto dep = mcl::stats::AnalyzeCrashText(
        "net.neoforged.fml.ModLoadingException: Missing or unsupported mandatory dependencies:\n\tMod ID: create, Requested by: create_addition\n",
        "", 1);
    CHECK(dep.suspectMod == "create");

    const auto mixin = mcl::stats::AnalyzeCrashText(
        "org.spongepowered.asm.mixin.transformer.throwables.MixinTransformerError: invalid mixin from mod sodium\n",
        "", 1);
    CHECK(mixin.suspectMod == "sodium");

    const auto gpu = mcl::stats::AnalyzeCrashText(
        "EXCEPTION_ACCESS_VIOLATION (0xc0000005) at pc=0x0, problematic frame: C [nvoglv64.dll+0x1234]\n",
        "", 1);
    CHECK(gpu.title.find("видеодрайвера") != std::string::npos);

    const auto dup = mcl::stats::AnalyzeCrashText(
        "net.neoforged.fml.loading.moddiscovery.DuplicateModsFoundException: duplicate mod id foo\n",
        "", 1);
    CHECK(dup.title.find("дубликаты") != std::string::npos);

    const auto zgc = mcl::stats::AnalyzeCrashText(
        "Unrecognized VM option 'ZGenerational'\nError: Could not create the Java Virtual Machine.\n",
        "", 1);
    CHECK(zgc.title.find("JVM") != std::string::npos);

    const auto heapConflict = mcl::stats::AnalyzeCrashText(
        "Error occurred during initialization of VM\nInvalid code heap sizes: NonNMethodCodeHeapSize (4K) + ProfiledCodeHeapSize (262144K) + NonProfiledCodeHeapSize (262144K) = 524292K is greater than ReservedCodeCacheSize (524288K).\n",
        "", 1);
    CHECK(heapConflict.title.find("JVM") != std::string::npos);

    const auto sanitized = mcl::launcher::SanitizeJvmArgs({
        "-XX:+UseZGC", "-XX:ReservedCodeCacheSize=512M",
        "-XX:NonProfiledCodeHeapSize=256M", "-XX:ProfiledCodeHeapSize=256M"
    });
    CHECK(sanitized[1] == "-XX:ReservedCodeCacheSize=544M");

    const auto validHeap = mcl::launcher::SanitizeJvmArgs({
        "-XX:+UseZGC", "-XX:ReservedCodeCacheSize=512M",
        "-XX:NonProfiledCodeHeapSize=240M", "-XX:ProfiledCodeHeapSize=240M"
    });
    CHECK(validHeap[1] == "-XX:ReservedCodeCacheSize=512M");

    CHECK(mcl::sync::IsProtectedPath("options.txt"));
    CHECK(mcl::sync::IsProtectedPath("servers.dat"));
    CHECK(mcl::sync::IsProtectedPath("shaderpacks/Complementary.zip"));
    CHECK(mcl::sync::IsProtectedPath("journeymap/data/mp/world.dat"));
    CHECK(mcl::sync::IsProtectedPath("config/sodium-options.json"));
    CHECK(mcl::sync::IsProtectedPath("config/iris.properties"));
    CHECK(!mcl::sync::IsProtectedPath("mods/create.jar"));
    CHECK(!mcl::sync::IsProtectedPath("config/create-common.toml"));

    CHECK(mcl::config::IsJavaMajorCompatible(8, 8));
    CHECK(!mcl::config::IsJavaMajorCompatible(21, 8));
    CHECK(mcl::config::IsJavaMajorCompatible(17, 17));
    CHECK(mcl::config::IsJavaMajorCompatible(21, 21));

    const auto fallback = mcl::stats::AnalyzeCrashText("Something unusual happened\n", "", 42);
    CHECK(fallback.exitCode == 42 && fallback.title.find("42") != std::string::npos);
}

static void TestExternalProfilesAndJvm() {
    // UnescapeJavaProperties on real TLauncher escaped strings + \uXXXX Cyrillic
    CHECK(mcl::importer::UnescapeJavaProperties("-XX\\:+UseZGC -XX\\:ReservedCodeCacheSize\\=512M") ==
          "-XX:+UseZGC -XX:ReservedCodeCacheSize=512M");
    CHECK(mcl::importer::UnescapeJavaProperties("C\\:\\\\Users\\\\outxorre") ==
          "C:\\Users\\outxorre");
    CHECK(mcl::importer::UnescapeJavaProperties("\\u041F\\u0440\\u0438\\u0432\\u0435\\u0442") ==
          "Привет");

    const fs::path base = fs::temp_directory_path() / "mcl_test_ext_v4";
    fs::remove_all(base);

    // TLauncher properties
    const fs::path tlProps = base / "tlauncher-2.0.properties";
    WriteTextFile(tlProps,
        "minecraft.args=-XX\\:+UseZGC -Dfile.encoding\\=UTF-8\n"
        "minecraft.memory.ram3=13158\n"
        "login.account=OldNick\n");
    std::string tlNick;
    const auto tlPreset = mcl::importer::ParseTLauncherProperties(tlProps, &tlNick);
    CHECK(tlPreset.has_value());
    CHECK(tlPreset->jvmArgs == "-XX:+UseZGC -Dfile.encoding=UTF-8");
    CHECK(tlPreset->ramMb == 13158);
    CHECK(tlNick == "OldNick");

    // TLauncher profiles
    const fs::path tlProf = base / "TlauncherProfiles.json";
    WriteTextFile(tlProf, R"({
        "accounts": {
            "2b11": { "username": "outxorre", "displayName": "outxorre", "type": "free" }
        },
        "selectedAccount": ""
    })");
    const auto tlNicks = mcl::importer::ParseTLauncherProfiles(tlProf);
    CHECK(tlNicks.size() == 1 && tlNicks[0].launcherName == "TLauncher" && tlNicks[0].nickname == "outxorre");

    // Prism accounts
    const fs::path prismAcc = base / "accounts.json";
    WriteTextFile(prismAcc, R"({
        "accounts": [
            { "active": false, "profile": { "name": "BackupNick" } },
            { "active": true,  "profile": { "name": "PrismMain" } }
        ]
    })");
    const auto prismNicks = mcl::importer::ParsePrismAccounts(prismAcc);
    CHECK(prismNicks.size() == 2 && prismNicks[0].nickname == "PrismMain" && prismNicks[1].nickname == "BackupNick");

    // Prism instance.cfg
    const fs::path prismCfg = base / "instance.cfg";
    WriteTextFile(prismCfg,
        "name=Create Pack\n"
        "OverrideJavaArgs=true\n"
        "JvmArgs=-XX:+UseG1GC -Dsome=1\n"
        "MaxMemAlloc=8192\n");
    const auto prismPreset = mcl::importer::ParsePrismCfg(prismCfg, "Prism Launcher — Create Pack");
    CHECK(prismPreset.has_value() && prismPreset->jvmArgs == "-XX:+UseG1GC -Dsome=1" && prismPreset->ramMb == 8192);

    // Official launcher profiles
    const fs::path offProf = base / "launcher_profiles.json";
    WriteTextFile(offProf, R"({
        "profiles": {
            "p1": { "name": "Forge 1.20.1", "javaArgs": "-Xmx6G -XX:+UseG1GC" },
            "p2": { "name": "Default Vanilla" }
        }
    })");
    const auto offPresets = mcl::importer::ParseOfficialLauncherProfiles(offProf);
    CHECK(offPresets.size() == 1 && offPresets[0].jvmArgs == "-Xmx6G -XX:+UseG1GC");

    fs::remove_all(base);
}

static void TestJavaSelectionAndNeoForgeClasspath() {
    CHECK(mcl::config::RequiredJavaMajorForMc("1.21.1") == 21);
    CHECK(mcl::config::RequiredJavaMajorForMc("1.20.6") == 21);
    CHECK(mcl::config::RequiredJavaMajorForMc("1.20.4") == 17);
    CHECK(mcl::config::RequiredJavaMajorForMc("1.16.5") == 8);

    CHECK(mcl::config::ParseJavaMajorFromPath("C:\\foo\\java-runtime-delta\\bin\\java.exe") == 21);
    CHECK(mcl::config::ParseJavaMajorFromPath("C:\\foo\\jdk-17.0.21.9-hotspot\\bin\\java.exe") == 17);
    CHECK(mcl::config::ParseJavaMajorFromPath("C:\\foo\\jre-21.0.11-windows-x64\\bin\\java.exe") == 21);

    std::vector<mcl::config::JavaInstallInfo> javas = {
        {"C:\\javas\\jdk-17\\bin\\java.exe", "Java 17", 17},
        {"C:\\javas\\java-runtime-delta\\bin\\java.exe", "Java 21", 21},
    };
    mcl::config::LauncherConfig cfg;
    cfg.javaPath = javas[0].path;
    mcl::config::InstanceConfig inst;
    inst.mcVersion = "1.21.1";
    CHECK(mcl::config::SelectBestJavaForInstance(cfg, inst, javas) == javas[1].path);

    // Real machine detection check: if Mojang Java 21 runtime exists, DetectJavaInstallations must find it
    const char* appDataEnv = std::getenv("APPDATA");
    if (appDataEnv) {
        const fs::path deltaJava = fs::path(appDataEnv) / ".minecraft" / "runtime" / "java-runtime-delta" /
                                   "windows" / "java-runtime-delta" / "bin" / "java.exe";
        std::error_code jec;
        if (fs::is_regular_file(deltaJava, jec)) {
            const auto detected = mcl::config::DetectJavaInstallations();
            bool foundFull21 = false;
            for (const auto& j : detected) {
                if (!j.isStrippedRuntime && j.majorVersion >= 21) {
                    foundFull21 = true;
                    break;
                }
            }
            CHECK(foundFull21);
        }
    }
    inst.customJavaPath = "C:\\custom\\java.exe";
    CHECK(mcl::config::SelectBestJavaForInstance(cfg, inst, javas) == "C:\\custom\\java.exe");

    // Verify NeoForge (BootstrapLauncher) excludes vanilla 1.21.1.jar from -cp, while Vanilla includes it
    const fs::path base = fs::temp_directory_path() / "mcl_test_cp_v5";
    fs::remove_all(base);
    const fs::path sharedDir = base / "shared";
    WriteTextFile(sharedDir / "versions" / "1.21.1" / "1.21.1.jar", "CLIENT");
    WriteTextFile(sharedDir / "libraries" / "com" / "example" / "lib" / "1.0" / "lib-1.0.jar", "LIB");

    mcl::config::InstanceConfig nfInst;
    nfInst.id = "nf";
    nfInst.mcVersion = "1.21.1";
    nfInst.loader = mcl::config::LoaderType::NeoForge;
    mcl::launcher::LaunchOptions opts{cfg, nfInst, sharedDir, base / "inst"};

    json nfJson = json::parse(R"({
        "id": "neoforge-21.1.241",
        "mainClass": "cpw.mods.bootstraplauncher.BootstrapLauncher",
        "libraries": [ { "name": "com.example:lib:1.0" } ],
        "arguments": { "jvm": [], "game": [] }
    })");
    const auto nfCmd = mcl::launcher::BuildLaunchCommand(opts, nfJson);
    std::string nfCp;
    for (size_t i = 0; i + 1 < nfCmd.args.size(); ++i) {
        if (nfCmd.args[i] == "-cp") nfCp = nfCmd.args[i + 1];
    }
    if (nfCp.find("lib-1.0.jar") == std::string::npos) {
        std::cerr << "DEBUG nfCp=[" << nfCp << "] base=[" << mcl::core::PathToUtf8(base) << "]\n";
        for (const auto& a : nfCmd.args) std::cerr << "  arg: " << a << "\n";
    }
    CHECK(nfCp.find("lib-1.0.jar") != std::string::npos);
    CHECK(nfCp.find("1.21.1.jar") == std::string::npos);

    json vanJson = nfJson;
    vanJson["mainClass"] = "net.minecraft.client.main.Main";
    const auto vanCmd = mcl::launcher::BuildLaunchCommand(opts, vanJson);
    std::string vanCp;
    for (size_t i = 0; i + 1 < vanCmd.args.size(); ++i) {
        if (vanCmd.args[i] == "-cp") vanCp = vanCmd.args[i + 1];
    }
    if (vanCp.find("1.21.1.jar") == std::string::npos) {
        std::cerr << "DEBUG vanCp=[" << vanCp << "]\n";
    }
    CHECK(vanCp.find("1.21.1.jar") != std::string::npos);

    fs::remove_all(base);
}

static void TestJavaPriorityAndLocalization() {
    // Stripped TLauncher starter JRE must NEVER beat full Mojang OpenJDK 21
    std::vector<mcl::config::JavaInstallInfo> javas = {
        {"C:\\Users\\x\\AppData\\Roaming\\.tlauncher\\starter\\jre_default\\jre-21.0.11-windows-x64\\bin\\java.exe", "Java 21 (stripped)", 21, 0, true},
        {"C:\\Users\\x\\AppData\\Roaming\\.minecraft\\runtime\\java-runtime-delta\\windows\\java-runtime-delta\\bin\\java.exe", "Java 21", 21, 2, false},
        {"C:\\javas\\jdk-17\\bin\\java.exe", "Java 17", 17, 3, false}
    };
    mcl::config::LauncherConfig cfg;
    cfg.javaPath = javas[0].path; // stripped!
    mcl::config::InstanceConfig inst;
    inst.mcVersion = "1.21.1";
    CHECK(mcl::config::SelectBestJavaForInstance(cfg, inst, javas) == javas[1].path);

    // Real machine detection check: if Mojang Java 21 runtime exists, DetectJavaInstallations must find it
    const char* appDataEnv = std::getenv("APPDATA");
    if (appDataEnv) {
        const fs::path deltaJava = fs::path(appDataEnv) / ".minecraft" / "runtime" / "java-runtime-delta" /
                                   "windows" / "java-runtime-delta" / "bin" / "java.exe";
        std::error_code jec;
        if (fs::is_regular_file(deltaJava, jec)) {
            const auto detected = mcl::config::DetectJavaInstallations();
            bool foundFull21 = false;
            for (const auto& j : detected) {
                if (!j.isStrippedRuntime && j.majorVersion >= 21) {
                    foundFull21 = true;
                    break;
                }
            }
            CHECK(foundFull21);
        }
    }

    // Language config round-trip
    const fs::path cfgPath = fs::temp_directory_path() / "mcl_test_lang_v6.json";
    cfg.language = "en";
    CHECK(mcl::config::SaveConfig(cfgPath, cfg));
    const auto reloaded = mcl::config::LoadConfig(cfgPath);
    CHECK(reloaded.language == "en");
    fs::remove(cfgPath);

    // Live RU/EN localization switching
    mcl::i18n::SetLangCode("en");
    CHECK(mcl::i18n::IsEn());
    CHECK(std::string(mcl::i18n::Tr("Играть", "Play")) == "Play");
    const auto oomEn = mcl::stats::AnalyzeCrashText("java.lang.OutOfMemoryError: Java heap space", "", 1);
    CHECK(oomEn.title.find("memory") != std::string::npos);
    const auto factsEn = mcl::stats::GenerateFunFacts({}, {}, 12, 1024 * 1024, false);
    CHECK(!factsEn.empty() && factsEn[0].highlight == "Ready for first launch");

    mcl::i18n::SetLangCode("ru");
    CHECK(!mcl::i18n::IsEn());
    CHECK(std::string(mcl::i18n::Tr("Играть", "Play")) == "Играть");
}

static void TestEasyShareAnd094Helpers() {
    // NormalizeManifestUrl
    CHECK(mcl::sync::NormalizeManifestUrl("100.121.112.61") == "http://100.121.112.61:8080/pack/manifest.json");
    CHECK(mcl::sync::NormalizeManifestUrl("192.168.1.5:9090") == "http://192.168.1.5:9090/pack/manifest.json");
    CHECK(mcl::sync::NormalizeManifestUrl("http://100.64.0.1:8080/pack/") == "http://100.64.0.1:8080/pack/manifest.json");
    CHECK(mcl::sync::NormalizeManifestUrl("http://example.com/custom.json") == "http://example.com/custom.json");

    // UUID validation / normalization
    CHECK(mcl::config::IsValidUuidString("2b118053-831d-49c1-998b-6de23004ae60"));
    CHECK(mcl::config::IsValidUuidString("2B118053831D49C1998B6DE23004AE60"));
    CHECK(!mcl::config::IsValidUuidString("not-a-uuid"));
    CHECK(mcl::config::NormalizeUuidString("2B118053831D49C1998B6DE23004AE60") == "2b118053-831d-49c1-998b-6de23004ae60");

    // Risky JVM args detection
    CHECK(mcl::importer::HasRiskyJvmArgs("-XX:+UseZGC -XX:+AlwaysPreTouch"));
    CHECK(mcl::importer::HasRiskyJvmArgs("-XX:+UseZGC"));
    CHECK(!mcl::importer::HasRiskyJvmArgs("-XX:+UseG1GC -XX:+UnlockExperimentalVMOptions"));

    // DetectNetworkAdapters should never crash
    const auto adapters = mcl::net::DetectNetworkAdapters();
    (void)adapters;

    // PackShareServer ephemeral port test (manifest alias, percent encoding, auth, traversal)
    const fs::path base = fs::temp_directory_path() / "mcl_test_share_094";
    fs::remove_all(base);
    WriteTextFile(base / "manifest.json", R"({"name":"TestPack"})");
    WriteTextFile(base / "resourcepacks" / "My Pack.zip", "ZIPDATA");

    mcl::net::PackShareServer srv;
    std::string srvErr;
    CHECK(srv.Start(base, 0, "secret123", srvErr));
    const int port = srv.ActivePort();
    CHECK(port > 0);
    const std::string host = "http://127.0.0.1:" + std::to_string(port);

    // Unauthorized without token
    const auto unauth = mcl::core::http::GetString(host + "/pack/manifest.json", {"", 5000, 1});
    CHECK(!unauth.ok && unauth.statusCode == 401);

    // /pack/manifest.json alias with Bearer token
    const auto packAlias = mcl::core::http::GetString(host + "/pack/manifest.json", {"secret123", 5000, 1});
    CHECK(packAlias.ok && packAlias.body.find("TestPack") != std::string::npos);

    // Direct /manifest.json
    const auto direct = mcl::core::http::GetString(host + "/manifest.json", {"secret123", 5000, 1});
    CHECK(direct.ok && direct.body.find("TestPack") != std::string::npos);

    // Percent-encoded filename
    const auto pct = mcl::core::http::GetString(host + "/pack/resourcepacks/My%20Pack.zip", {"secret123", 5000, 1});
    CHECK(pct.ok && pct.body == "ZIPDATA");

    // Path traversal blocked
    const auto trav = mcl::core::http::GetString(host + "/pack/..%2Fsecret.txt", {"secret123", 5000, 1});
    CHECK(!trav.ok && (trav.statusCode == 403 || trav.statusCode == 404));

    srv.Stop();
    fs::remove_all(base);

    // Config round-trip for customUuid & offlineLanEnabled
    const fs::path cfgPath = fs::temp_directory_path() / "mcl_test_cfg_094.json";
    mcl::config::LauncherConfig cfg;
    cfg.customUuid = "2b118053-831d-49c1-998b-6de23004ae60";
    cfg.offlineLanEnabled = false;
    CHECK(mcl::config::SaveConfig(cfgPath, cfg));
    const auto loaded = mcl::config::LoadConfig(cfgPath);
    CHECK(loaded.customUuid == "2b118053-831d-49c1-998b-6de23004ae60");
    CHECK(!loaded.offlineLanEnabled);
    fs::remove(cfgPath);

    // Protected path for auto-managed offline LAN mod
    CHECK(mcl::sync::IsProtectedPath("mods/_apex_offline_lan.jar"));
}

static void Test095CompatibilityAndEdgeCases() {
    const fs::path base = fs::temp_directory_path() / mcl::core::Utf8ToPath("mcl_test_095_Тест Юзер's (ПК)");
    fs::remove_all(base);

    // 1. Logger init, Cyrillic path, 5-file rotation, system banner
    const fs::path logPath = base / "logs" / "apex_launcher.log";
    for (int i = 0; i < 6; ++i) {
        mcl::core::log::Init(logPath, 5);
        mcl::core::log::Info("Test", "Run #" + std::to_string(i));
        mcl::core::log::LogSystemBanner("0.9.5", "TestGPU", false, base);
        mcl::core::log::Shutdown();
    }
    CHECK(fs::is_regular_file(logPath));
    CHECK(fs::is_regular_file(base / "logs" / "apex_launcher.1.log"));
    CHECK(fs::is_regular_file(base / "logs" / "apex_launcher.4.log"));
    CHECK(!fs::is_regular_file(base / "logs" / "apex_launcher.5.log"));
    const std::string logContent = ReadTextFile(logPath);
    CHECK(logContent.find("Run #5") != std::string::npos);
    CHECK(logContent.find("static /MT") != std::string::npos);

    // 2. Zero-copy ExportClientPack + PackShareServer strict whitelist + Cyrillic/spaces/apostrophe
    const fs::path instDir = base / mcl::core::Utf8ToPath("Сборка '1");
    const fs::path manifestDir = base / "shared_manifest";
    WriteTextFile(instDir / "mods" / "create.jar", "CREATE_MOD");
    WriteTextFile(instDir / "mods" / "_apex_offline_lan.jar", "SECRET_LAN");
    WriteTextFile(instDir / "config" / "cfg.toml", "k=v\n");
    WriteTextFile(instDir / "resourcepacks" / mcl::core::Utf8ToPath("Мой Пак.zip"), "RP_DATA");
    WriteTextFile(instDir / "saves" / "W" / "level.dat", "SAVE_SECRET");
    WriteTextFile(instDir / "options.txt", "OPTIONS_SECRET");
    WriteTextFile(instDir / "untracked" / "foo.txt", "UNTRACKED_SECRET");
    WriteTextFile(base / "secret.txt", "PARENT_SECRET");

    mcl::config::InstanceConfig inst;
    inst.id = "pack_095";
    inst.name = "Тест Сборка '1";
    inst.mcVersion = "1.21.1";
    inst.loader = mcl::config::LoaderType::NeoForge;
    inst.loaderVersion = "21.1.241";

    mcl::exporter::ClientExportOptions eopts;
    eopts.outputDir = manifestDir;
    eopts.baseUrl = "http://127.0.0.1:8080/pack/";
    eopts.packVersion = "1.2.3";
    eopts.trackedDirs = {"mods", "config", "resourcepacks"};
    eopts.copyFiles = false;

    const auto eres = mcl::exporter::ExportClientPack(inst, instDir, eopts);
    CHECK(eres.ok && eres.filesExported == 3);
    CHECK(fs::is_regular_file(manifestDir / "manifest.json"));
    // Zero-copy check: NO mod/config/resourcepack files duplicated into manifestDir
    CHECK(!fs::exists(manifestDir / "mods"));
    CHECK(!fs::exists(manifestDir / "config"));
    CHECK(!fs::exists(manifestDir / "resourcepacks"));

    mcl::net::PackShareServer srv;
    std::string srvErr;
    CHECK(srv.Start(instDir, 0, "", srvErr, eres.manifestPath, {"mods", "config", "resourcepacks"}));
    const std::string host = "http://127.0.0.1:" + std::to_string(srv.ActivePort());

    // Allowed routes -> 200 OK
    const auto rMan1 = mcl::core::http::GetString(host + "/pack/manifest.json", {"", 4000, 1});
    CHECK(rMan1.ok && rMan1.body.find("\"1.2.3\"") != std::string::npos);
    const auto rMan2 = mcl::core::http::GetString(host + "/manifest.json", {"", 4000, 1});
    CHECK(rMan2.ok && rMan2.body.find("\"1.2.3\"") != std::string::npos);
    const auto rMod = mcl::core::http::GetString(host + "/pack/mods/create.jar", {"", 4000, 1});
    CHECK(rMod.ok && rMod.body == "CREATE_MOD");
    // Percent-encoded Cyrillic + space filename
    const auto rRp = mcl::core::http::GetString(
        host + "/pack/resourcepacks/%D0%9C%D0%BE%D0%B9%20%D0%9F%D0%B0%D0%BA.zip", {"", 4000, 1});
    CHECK(rRp.ok && rRp.body == "RP_DATA");

    // Blocked routes -> strictly 403
    const auto bSave = mcl::core::http::GetString(host + "/pack/saves/W/level.dat", {"", 4000, 1});
    CHECK(!bSave.ok && bSave.statusCode == 403);
    const auto bOpt = mcl::core::http::GetString(host + "/pack/options.txt", {"", 4000, 1});
    CHECK(!bOpt.ok && bOpt.statusCode == 403);
    const auto bLan = mcl::core::http::GetString(host + "/pack/mods/_apex_offline_lan.jar", {"", 4000, 1});
    CHECK(!bLan.ok && bLan.statusCode == 403);
    const auto bUntracked = mcl::core::http::GetString(host + "/pack/untracked/foo.txt", {"", 4000, 1});
    CHECK(!bUntracked.ok && bUntracked.statusCode == 403);
    const auto bTrav = mcl::core::http::GetString(host + "/pack/..%2Fsecret.txt", {"", 4000, 1});
    CHECK(!bTrav.ok && (bTrav.statusCode == 403 || bTrav.statusCode == 404));
    srv.Stop();

    // 3. Corrupted JSON resilience (empty, garbage, UTF-8 BOM)
    const fs::path badCfg = base / "bad_cfg.json";
    WriteTextFile(badCfg, "");
    CHECK(!mcl::config::LoadConfig(badCfg).playerName.empty());
    WriteTextFile(badCfg, "{not valid json!!!");
    CHECK(!mcl::config::LoadConfig(badCfg).playerName.empty());
    WriteTextFile(badCfg, "\xEF\xBB\xBF{\"player_name\":\"BomUser\"}");
    (void)mcl::config::LoadConfig(badCfg);

    WriteTextFile(instDir / "instance_stats.json", "CORRUPT{{{");
    const auto badStats = mcl::stats::LoadInstanceStats(instDir);
    CHECK(badStats.totalPlaytimeSeconds == 0);

    CHECK(!mcl::sync::ParseManifestJson("").ok);
    CHECK(!mcl::sync::ParseManifestJson("garbage").ok);
    CHECK(!mcl::sync::ParseManifestJson("[]").ok);

    // 4. Deep Cyrillic path + 120-library classpath BuildLaunchCommand
    const fs::path sharedDeep = base / mcl::core::Utf8ToPath("общий кэш (тест)");
    json bigLibs = json::array();
    for (int i = 0; i < 120; ++i) {
        const std::string ver = "1." + std::to_string(i);
        const std::string jarRel = "com/apex/lib" + std::to_string(i) + "/" + ver + "/lib" + std::to_string(i) + "-" + ver + ".jar";
        WriteTextFile(sharedDeep / "libraries" / jarRel, "J");
        bigLibs.push_back(json{{"name", "com.apex:lib" + std::to_string(i) + ":" + ver}});
    }
    json bigVer = {{"id", "neoforge-21.1.241"}, {"mainClass", "cpw.mods.bootstraplauncher.BootstrapLauncher"}, {"libraries", bigLibs}, {"arguments", {{"jvm", json::array()}, {"game", json::array()}}}};
    mcl::config::LauncherConfig lcfg;
    mcl::launcher::LaunchOptions lopts{lcfg, inst, sharedDeep, instDir};
    const auto lcmd = mcl::launcher::BuildLaunchCommand(lopts, bigVer);
    CHECK(!lcmd.fullCommandLine.empty() && lcmd.fullCommandLine.size() > 8000);

    // 5. Fast FetchManifest failure on unreachable port
    const auto tStart = std::chrono::steady_clock::now();
    const auto failMan = mcl::sync::FetchManifest("http://127.0.0.1:59999/pack/manifest.json", {}, {}, 1500, 1);
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - tStart).count();
    CHECK(!failMan.ok);
    CHECK(elapsedMs < 10000);

    fs::remove_all(base);
}

int main() {
    const std::string savedLang = mcl::config::ReadPreferredLanguage();

    TestCryptoAndEncoding();
    TestConfigRoundTrip();
    TestSyncAndExport();
    TestStatsAndFunFacts();
    TestPackImporterRealTLauncherFormat();
    TestUpdaterAndDiscord();
    TestCrashAnalyzer();
    TestExternalProfilesAndJvm();
    TestJavaSelectionAndNeoForgeClasspath();
    TestJavaPriorityAndLocalization();
    TestEasyShareAnd094Helpers();
    Test095CompatibilityAndEdgeCases();

    mcl::config::WritePreferredLanguage(savedLang);

    if (g_failures == 0) {
        std::cout << "ALL APEX NATIVE MC 0.9.5 TESTS PASSED\n";
        return 0;
    }
    std::cerr << "TESTS FAILED: " << g_failures << "\n";
    return 1;
}
