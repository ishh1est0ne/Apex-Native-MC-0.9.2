#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace mcl::stats {

struct CrashDiagnosis {
    std::string title;
    std::string explanation;
    std::string suspectMod;
    uint32_t exitCode = 0;
    std::filesystem::path crashReportPath;
    std::filesystem::path latestLogPath;
    std::string excerpt;
};

CrashDiagnosis AnalyzeCrashText(const std::string& reportText,
                                const std::string& latestLogTail,
                                uint32_t exitCode);

CrashDiagnosis AnalyzeCrash(const std::filesystem::path& instanceDir,
                            uint32_t exitCode);

} // namespace mcl::stats
