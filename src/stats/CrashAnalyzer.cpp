#include "stats/CrashAnalyzer.h"
#include "core/Encoding.h"
#include "i18n/I18n.h"
#include "stats/StatsTracker.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <vector>

namespace mcl::stats {

namespace fs = std::filesystem;

namespace {

std::string ReadTail(const fs::path& path, size_t maxBytes) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return {};
    const std::streamoff size = in.tellg();
    if (size <= 0) return {};
    const size_t toRead = std::min<size_t>(static_cast<size_t>(size), maxBytes);
    in.seekg(size - static_cast<std::streamoff>(toRead));
    std::string buf(toRead, '\0');
    in.read(buf.data(), static_cast<std::streamsize>(toRead));
    return buf;
}

std::string ReadHead(const fs::path& path, size_t maxBytes) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return {};
    std::string buf(maxBytes, '\0');
    in.read(buf.data(), static_cast<std::streamsize>(maxBytes));
    buf.resize(static_cast<size_t>(in.gcount()));
    return buf;
}

std::string ExtractAfter(const std::string& text, const std::string& marker) {
    const auto pos = text.find(marker);
    if (pos == std::string::npos) return {};
    size_t start = pos + marker.size();
    while (start < text.size() && (text[start] == ' ' || text[start] == ':' || text[start] == '\'' || text[start] == '"')) {
        ++start;
    }
    size_t end = start;
    while (end < text.size() && text[end] != ' ' && text[end] != '\n' && text[end] != '\r' &&
           text[end] != '\'' && text[end] != '"' && text[end] != ')' && text[end] != ',') {
        ++end;
    }
    return core::Trim(text.substr(start, end - start));
}

std::string ExtractExcerpt(const std::string& text) {
    if (text.empty()) return {};
    std::istringstream ss(text);
    std::string line;
    std::vector<std::string> hits;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string lower = core::ToLowerAscii(line);
        if (lower.find("exception") != std::string::npos ||
            lower.find("error") != std::string::npos ||
            lower.find("caused by") != std::string::npos ||
            lower.find("description:") != std::string::npos ||
            lower.find("missing") != std::string::npos ||
            lower.find("mixin") != std::string::npos ||
            lower.find("fatal") != std::string::npos) {
            hits.push_back(core::TruncateUtf8(core::Trim(line), 140));
            if (hits.size() >= 14) break;
        }
    }
    if (hits.empty()) {
        std::istringstream fallback(text);
        int count = 0;
        while (std::getline(fallback, line) && count < 10) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!core::Trim(line).empty()) {
                hits.push_back(core::TruncateUtf8(core::Trim(line), 140));
                ++count;
            }
        }
    }
    std::string out;
    for (size_t i = 0; i < hits.size(); ++i) {
        if (i > 0) out.push_back('\n');
        out += hits[i];
    }
    return out;
}

} // namespace

CrashDiagnosis AnalyzeCrashText(const std::string& reportText,
                                const std::string& latestLogTail,
                                uint32_t exitCode) {
    CrashDiagnosis d;
    d.exitCode = exitCode;
    const std::string combined = reportText.empty() ? latestLogTail : (reportText + "\n" + latestLogTail);
    const std::string lower = core::ToLowerAscii(combined);

    if (lower.find("outofmemoryerror") != std::string::npos ||
        lower.find("java heap space") != std::string::npos ||
        lower.find("metaspace") != std::string::npos ||
        exitCode == 137) {
        d.title = i18n::Tr("Нехватка оперативной памяти (RAM)", "Out of memory (RAM)");
        d.explanation = i18n::Tr(
            "Игре не хватило выделенной оперативной памяти. Увеличьте лимит ОЗУ в карточке «Память» или в настройках сборки (обычно для крупных сборок нужно 6-10 ГБ).",
            "Minecraft ran out of allocated memory. Increase RAM in the Memory card or instance settings (heavy packs usually need 6-10 GB).");
    } else if (lower.find("unsupportedclassversionerror") != std::string::npos ||
               lower.find("compiled by a more recent version of the java") != std::string::npos) {
        d.title = i18n::Tr("Неподходящая версия Java", "Incompatible Java version");
        d.explanation = i18n::Tr(
            "Для этой версии Minecraft или одного из модов нужна более новая Java (для 1.20.5+ и 1.21+ требуется Java 21, для 1.18–1.20.4 — Java 17). Выберите нужную Java в настройках.",
            "This Minecraft version or mod needs a newer Java runtime (1.20.5+/1.21+ require Java 21, 1.18–1.20.4 require Java 17). Pick the right Java in settings.");
    } else if (lower.find("duplicatemodsfoundexception") != std::string::npos ||
               lower.find("duplicate mod") != std::string::npos) {
        d.title = i18n::Tr("Найдены дубликаты модов", "Duplicate mods found");
        d.explanation = i18n::Tr(
            "В папке mods оказались две копии или две версии одного и того же мода. Откройте папку mods и удалите лишний файл.",
            "The mods folder contains two copies or versions of the same mod. Open mods and remove the duplicate file.");
    } else if (lower.find("missing or unsupported mandatory dependencies") != std::string::npos ||
               lower.find("modloadingexception") != std::string::npos ||
               lower.find("modfileloadingexception") != std::string::npos ||
               (lower.find("requires ") != std::string::npos && lower.find("mod ") != std::string::npos)) {
        d.title = i18n::Tr("Не хватает зависимости или конфликт модов", "Missing dependency or mod conflict");
        d.explanation = i18n::Tr(
            "Один из модов не смог загрузиться из-за отсутствующей библиотеки или несовместимой версии. Проверьте список модов и доустановите нужную зависимость.",
            "A mod failed to load due to a missing library or incompatible version. Check your mod list and install the required dependency.");
        d.suspectMod = ExtractAfter(combined, "Mod ID:");
        if (d.suspectMod.empty()) d.suspectMod = ExtractAfter(combined, "mod id");
    } else if (lower.find("mixintransformererror") != std::string::npos ||
               lower.find("mixinapplyerror") != std::string::npos ||
               lower.find("invalidmixinexception") != std::string::npos) {
        d.title = i18n::Tr("Ошибка совместимости мода (Mixin)", "Mod compatibility error (Mixin)");
        d.explanation = i18n::Tr(
            "Один из модов несовместим с текущей версией Minecraft, загрузчика или другим модом. Попробуйте обновить или временно отключить указанный мод.",
            "A mod conflicts with this Minecraft version, loader, or another mod. Try updating or disabling the suspect mod.");
        d.suspectMod = ExtractAfter(combined, "from mod");
        if (d.suspectMod.empty()) d.suspectMod = ExtractAfter(combined, "mixin");
    } else if (lower.find("exception_access_violation") != std::string::npos ||
               lower.find("nvoglv64.dll") != std::string::npos ||
               lower.find("atio6axx.dll") != std::string::npos ||
               lower.find("ig75icd64.dll") != std::string::npos ||
               lower.find("glfw_format_unavailable") != std::string::npos ||
               (lower.find("opengl") != std::string::npos && lower.find("error") != std::string::npos)) {
        d.title = i18n::Tr("Сбой видеодрайвера или графики", "Graphics driver / OpenGL crash");
        d.explanation = i18n::Tr(
            "Возникла ошибка OpenGL/драйвера видеокарты. Обновите драйвер GPU или проверьте совместимость шейдер-паков и модов оптимизации (Sodium/Embeddium/Oculus).",
            "An OpenGL/GPU driver fault occurred. Update your GPU driver or check shader packs and rendering mods (Sodium/Embeddium/Oculus).");
    } else if (lower.find("unrecognized vm option") != std::string::npos ||
               lower.find("could not create the java virtual machine") != std::string::npos ||
               lower.find("error occurred during initialization of vm") != std::string::npos ||
               lower.find("invalid code heap sizes") != std::string::npos) {
        d.title = i18n::Tr("Несовместимые аргументы JVM / версия Java", "Incompatible JVM flags / Java version");
        d.explanation = i18n::Tr(
            "Один из флагов JVM (например, -XX:+ZGenerational или конфликт ReservedCodeCacheSize / CodeHeapSize) не поддерживается выбранной версией Java. Выберите полную Java 21 (java-runtime-delta или JDK 21) в настройках или проверьте аргументы сборки.",
            "A JVM flag (such as -XX:+ZGenerational or a ReservedCodeCacheSize / CodeHeapSize conflict) is invalid for the selected Java version. Pick the right Java runtime or check your JVM arguments.");
    } else {
        d.title = std::string(i18n::Tr("Неожиданный сбой (код ", "Unexpected crash (code ")) + std::to_string(exitCode) + ")";
        d.explanation = i18n::Tr(
            "Игра завершилась с ошибкой. Откройте крашлог или latest.log ниже, чтобы посмотреть полную причину сбоя.",
            "Minecraft exited with an error. Open the crash report or latest.log below for full details.");
    }

    d.excerpt = ExtractExcerpt(reportText.empty() ? latestLogTail : reportText);
    return d;
}

CrashDiagnosis AnalyzeCrash(const fs::path& instanceDir, uint32_t exitCode) {
    const auto crashPath = FindLatestCrashReport(instanceDir);
    const auto logPath = FindLatestLog(instanceDir);

    std::string reportText;
    if (crashPath.has_value()) {
        reportText = ReadHead(*crashPath, 48 * 1024);
    }
    std::string logTail;
    if (logPath.has_value()) {
        logTail = ReadTail(*logPath, 48 * 1024);
    }
    const fs::path launcherOutLog = instanceDir / "logs" / "launcher_game_output.log";
    std::error_code ec;
    if (fs::is_regular_file(launcherOutLog, ec)) {
        const std::string earlyTail = ReadTail(launcherOutLog, 48 * 1024);
        if (!earlyTail.empty()) {
            logTail = logTail.empty() ? earlyTail : (logTail + "\n" + earlyTail);
        }
    }

    CrashDiagnosis d = AnalyzeCrashText(reportText, logTail, exitCode);
    if (crashPath.has_value()) d.crashReportPath = *crashPath;
    if (logPath.has_value()) d.latestLogPath = *logPath;
    else if (fs::is_regular_file(launcherOutLog, ec)) d.latestLogPath = launcherOutLog;
    return d;
}

} // namespace mcl::stats
