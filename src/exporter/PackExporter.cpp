#include "exporter/PackExporter.h"
#include "core/Crypto.h"
#include "core/Encoding.h"
#include "i18n/I18n.h"
#include "sync/SyncManager.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <fstream>

namespace mcl::exporter {

namespace fs = std::filesystem;
using json = nlohmann::json;

bool IsLikelyClientOnlyMod(const std::string& jarFilename) {
    static constexpr std::array<const char*, 28> kPatterns = {
        "oculus", "iris", "sodium", "embeddium", "rubidium", "optifine",
        "xaero", "journeymap", "soundphysics", "sound-physics", "ambientsounds",
        "fancymenu", "drippyloadingscreen", "modmenu", "appleskin",
        "entityculling", "immediatelyfast", "irisflw", "betterf3", "blur",
        "dynamiclights", "lambdynamiclights", "essential", "distanthorizons",
        "moreculling", "reeses_sodium", "chatanimation", "skinlayers"
    };

    const std::string lower = core::ToLowerAscii(jarFilename);
    for (const char* pat : kPatterns) {
        if (lower.find(pat) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::vector<ServerModEntry> ScanInstanceModsForServer(const fs::path& instanceDir) {
    std::vector<ServerModEntry> out;
    const fs::path modsDir = instanceDir / "mods";
    std::error_code ec;
    if (!fs::is_directory(modsDir, ec)) return out;

    for (const auto& entry : fs::directory_iterator(modsDir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = core::ToLowerAscii(core::PathToUtf8(entry.path().extension()));
        if (ext != ".jar") continue;

        ServerModEntry mod;
        mod.filename = core::PathToUtf8(entry.path().filename());
        if (core::ToLowerAscii(mod.filename) == "_apex_offline_lan.jar") continue;
        mod.fullPath = entry.path();
        mod.sizeBytes = entry.file_size(ec);
        mod.likelyClientOnly = IsLikelyClientOnlyMod(mod.filename);
        mod.include = !mod.likelyClientOnly;
        out.push_back(std::move(mod));
    }

    std::sort(out.begin(), out.end(), [](const ServerModEntry& a, const ServerModEntry& b) {
        return core::ToLowerAscii(a.filename) < core::ToLowerAscii(b.filename);
    });
    return out;
}

ExportResult ExportClientPack(const config::InstanceConfig& inst,
                              const fs::path& instanceDir,
                              const ClientExportOptions& opts,
                              ExportProgressFn progressCb,
                              std::stop_token st) {
    ExportResult res;
    if (opts.outputDir.empty()) {
        res.error = i18n::Tr("Не указана папка экспорта", "Export folder not specified");
        return res;
    }

    std::error_code ec;
    fs::create_directories(opts.outputDir, ec);
    if (ec) {
        res.error = std::string(i18n::Tr("Не удалось создать папку экспорта: ", "Failed to create export folder: ")) + ec.message();
        return res;
    }

    // Collect files from trackedDirs excluding protected paths
    struct FileToPack {
        fs::path src;
        std::string relNorm;
        uint64_t size = 0;
    };
    std::vector<FileToPack> files;

    for (const auto& dirName : opts.trackedDirs) {
        const std::string normDir = core::NormalizeRelPath(dirName);
        if (normDir.empty() || !core::IsSafeRelativePath(normDir) || sync::IsProtectedPath(normDir)) {
            continue;
        }
        const fs::path srcDir = instanceDir / core::Utf8ToPath(normDir);
        if (!fs::is_directory(srcDir, ec)) continue;

        for (const auto& entry : fs::recursive_directory_iterator(srcDir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const fs::path relFs = fs::relative(entry.path(), instanceDir, ec);
            if (ec) continue;
            const std::string relNorm = core::NormalizeRelPath(core::PathToUtf8(relFs));
            if (sync::IsProtectedPath(relNorm)) continue;
            files.push_back({entry.path(), relNorm, entry.file_size(ec)});
        }
    }

    std::sort(files.begin(), files.end(), [](const FileToPack& a, const FileToPack& b) {
        return a.relNorm < b.relNorm;
    });

    json manifest;
    manifest["name"] = inst.name;
    manifest["version"] = opts.packVersion.empty() ? "1.0.0" : opts.packVersion;
    manifest["mc_version"] = inst.mcVersion;
    manifest["loader"] = config::LoaderTypeToString(inst.loader);
    manifest["loader_version"] = inst.loaderVersion;
    manifest["base_url"] = core::Trim(opts.baseUrl);
    manifest["created_at"] = core::FormatTimestampNow();
    manifest["tracked_dirs"] = opts.trackedDirs;
    manifest["files"] = json::array();

    for (size_t i = 0; i < files.size(); ++i) {
        if (st.stop_requested()) {
            res.error = i18n::Tr("Экспорт отменён", "Export canceled");
            return res;
        }
        const auto& f = files[i];
        if (progressCb) {
            progressCb(static_cast<float>(i) / static_cast<float>(std::max<size_t>(1, files.size())),
                       std::string(opts.copyFiles
                           ? i18n::Tr("Хеширование и копирование: ", "Hashing & copying: ")
                           : i18n::Tr("Хеширование (zero-copy): ", "Hashing (zero-copy): ")) + f.relNorm);
        }

        const std::string sha256 = core::crypto::Sha256File(f.src, st);
        if (sha256.empty()) {
            res.error = std::string(i18n::Tr("Не удалось вычислить SHA-256 для: ", "Failed to compute SHA-256 for: ")) + f.relNorm;
            return res;
        }

        if (opts.copyFiles) {
            const fs::path dest = opts.outputDir / core::Utf8ToPath(f.relNorm);
            fs::create_directories(dest.parent_path(), ec);
            fs::copy_file(f.src, dest, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                res.error = std::string(i18n::Tr("Ошибка копирования ", "Copy failed for ")) + f.relNorm + ": " + ec.message();
                return res;
            }
        }

        manifest["files"].push_back(json{
            {"path", f.relNorm},
            {"url", core::JoinUrl(opts.baseUrl, f.relNorm)},
            {"sha256", sha256},
            {"size", f.size}
        });
        ++res.filesExported;
    }

    const fs::path manifestPath = opts.outputDir / "manifest.json";
    {
        std::ofstream out(manifestPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            res.error = i18n::Tr("Не удалось записать manifest.json", "Failed to write manifest.json");
            return res;
        }
        const std::string dumped = manifest.dump(2) + "\n";
        out.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
    }

    res.ok = true;
    res.manifestPath = manifestPath;
    if (progressCb) progressCb(1.0f, i18n::Tr("Клиентский пакет сформирован", "Client pack exported"));
    return res;
}

ExportResult ExportServerPack(const config::InstanceConfig& inst,
                              const fs::path& instanceDir,
                              const ServerExportOptions& opts,
                              ExportProgressFn progressCb,
                              std::stop_token st) {
    ExportResult res;
    if (opts.outputDir.empty()) {
        res.error = i18n::Tr("Не указана папка экспорта", "Export folder not specified");
        return res;
    }

    std::error_code ec;
    const fs::path outMods = opts.outputDir / "mods";
    const fs::path outConfig = opts.outputDir / "config";
    fs::create_directories(outMods, ec);
    if (ec) {
        res.error = std::string(i18n::Tr("Не удалось создать папку сервера: ", "Failed to create server folder: ")) + ec.message();
        return res;
    }

    // Copy selected mods
    size_t includedCount = 0;
    for (const auto& m : opts.mods) {
        if (m.include) ++includedCount;
    }
    size_t copiedMods = 0;
    for (const auto& m : opts.mods) {
        if (st.stop_requested()) {
            res.error = i18n::Tr("Экспорт отменён", "Export canceled");
            return res;
        }
        if (!m.include) continue;
        if (progressCb) {
            progressCb(0.6f * (static_cast<float>(copiedMods) / static_cast<float>(std::max<size_t>(1, includedCount))),
                       std::string(i18n::Tr("Копирование мода: ", "Copying mod: ")) + m.filename);
        }
        const fs::path dest = outMods / core::Utf8ToPath(m.filename);
        fs::copy_file(m.fullPath, dest, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            res.error = std::string(i18n::Tr("Ошибка копирования мода ", "Failed to copy mod ")) + m.filename + ": " + ec.message();
            return res;
        }
        ++copiedMods;
        ++res.filesExported;
    }

    // Copy config/ if present
    const fs::path srcConfig = instanceDir / "config";
    if (fs::is_directory(srcConfig, ec)) {
        if (progressCb) progressCb(0.75f, i18n::Tr("Копирование config/...", "Copying config/..."));
        for (const auto& entry : fs::recursive_directory_iterator(srcConfig, ec)) {
            if (st.stop_requested()) {
                res.error = i18n::Tr("Экспорт отменён", "Export canceled");
                return res;
            }
            if (!entry.is_regular_file(ec)) continue;
            const fs::path rel = fs::relative(entry.path(), srcConfig, ec);
            if (ec) continue;
            const fs::path dest = outConfig / rel;
            fs::create_directories(dest.parent_path(), ec);
            fs::copy_file(entry.path(), dest, fs::copy_options::overwrite_existing, ec);
            if (!ec) {
                ++res.filesExported;
            }
        }
    }

    const int minGb = std::max(1, opts.minRamGb);
    const int maxGb = std::max(minGb, opts.maxRamGb);

    // Build start.sh strictly with Unix LF (\n)
    std::string sh;
    sh += "#!/usr/bin/env bash\n";
    sh += "set -euo pipefail\n\n";
    sh += "# Server launch script for: " + inst.name + "\n";
    sh += "# Loader: " + inst.LoaderBadge() + "\n\n";
    sh += "MIN_RAM=\"" + std::to_string(minGb) + "G\"\n";
    sh += "MAX_RAM=\"" + std::to_string(maxGb) + "G\"\n\n";

    sh += "JVM_FLAGS=(\n";
    sh += "  \"-Xms${MIN_RAM}\"\n";
    sh += "  \"-Xmx${MAX_RAM}\"\n";
    if (opts.useAikarFlags) {
        sh += "  \"-XX:+UseG1GC\"\n";
        sh += "  \"-XX:+ParallelRefProcEnabled\"\n";
        sh += "  \"-XX:MaxGCPauseMillis=200\"\n";
        sh += "  \"-XX:+UnlockExperimentalVMOptions\"\n";
        sh += "  \"-XX:+DisableExplicitGC\"\n";
        sh += "  \"-XX:+AlwaysPreTouch\"\n";
        sh += "  \"-XX:G1NewSizePercent=30\"\n";
        sh += "  \"-XX:G1MaxNewSizePercent=40\"\n";
        sh += "  \"-XX:G1HeapRegionSize=8M\"\n";
        sh += "  \"-XX:G1ReservePercent=20\"\n";
        sh += "  \"-XX:G1HeapWastePercent=5\"\n";
        sh += "  \"-XX:G1MixedGCCountTarget=4\"\n";
        sh += "  \"-XX:InitiatingHeapOccupancyPercent=15\"\n";
        sh += "  \"-XX:G1MixedGCLiveThresholdPercent=90\"\n";
        sh += "  \"-XX:G1RSetUpdatingPauseTimePercent=5\"\n";
        sh += "  \"-XX:SurvivorRatio=32\"\n";
        sh += "  \"-XX:+PerfDisableSharedMem\"\n";
        sh += "  \"-XX:MaxTenuringThreshold=1\"\n";
    }
    sh += ")\n\n";

    if (inst.loader == config::LoaderType::NeoForge && !inst.loaderVersion.empty()) {
        const std::string unixArgs = "libraries/net/neoforged/neoforge/" + inst.loaderVersion + "/unix_args.txt";
        sh += "if [[ ! -f \"" + unixArgs + "\" ]]; then\n";
        sh += "  echo \"[ERROR] NeoForge server files missing. Run:\"\n";
        sh += "  echo \"  java -jar neoforge-" + inst.loaderVersion + "-installer.jar --installServer\"\n";
        sh += "  exit 1\n";
        sh += "fi\n\n";
        sh += "exec java \"${JVM_FLAGS[@]}\" @\"" + unixArgs + "\" nogui \"$@\"\n";
    } else {
        sh += "if [[ ! -f \"server.jar\" ]]; then\n";
        sh += "  echo \"[ERROR] Place Vanilla server.jar (" + inst.mcVersion + ") next to start.sh\"\n";
        sh += "  exit 1\n";
        sh += "fi\n\n";
        sh += "exec java \"${JVM_FLAGS[@]}\" -jar server.jar nogui \"$@\"\n";
    }

    const fs::path startShPath = opts.outputDir / "start.sh";
    {
        std::ofstream out(startShPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            res.error = i18n::Tr("Не удалось записать start.sh", "Failed to write start.sh");
            return res;
        }
        out.write(sh.data(), static_cast<std::streamsize>(sh.size()));
    }

    // Write eula.txt (LF)
    {
        std::ofstream out(opts.outputDir / "eula.txt", std::ios::binary | std::ios::trunc);
        out << "# Change false to true to accept Minecraft EULA (https://aka.ms/MinecraftEULA)\n";
        out << "eula=false\n";
    }

    // Write README_LINUX.txt (LF)
    {
        std::ofstream out(opts.outputDir / "README_LINUX.txt", std::ios::binary | std::ios::trunc);
        out << "Server Pack: " << inst.name << "\n";
        out << "Loader: " << inst.LoaderBadge() << "\n";
        out << "Generated: " << core::FormatTimestampNow() << "\n\n";
        out << "Steps on Linux server:\n";
        out << "1. Upload this folder to your server.\n";
        if (inst.loader == config::LoaderType::NeoForge && !inst.loaderVersion.empty()) {
            out << "2. Install NeoForge server files:\n";
            out << "   java -jar neoforge-" << inst.loaderVersion << "-installer.jar --installServer\n";
        } else {
            out << "2. Download Vanilla server.jar for " << inst.mcVersion << " into this folder.\n";
        }
        out << "3. Edit eula.txt -> eula=true\n";
        out << "4. chmod +x start.sh && ./start.sh\n";
    }

    res.ok = true;
    res.startScriptPath = startShPath;
    if (progressCb) progressCb(1.0f, i18n::Tr("Серверный пакет для Linux сформирован", "Linux server pack exported"));
    return res;
}

} // namespace mcl::exporter
