#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace mcl::core::log {

enum class Level {
    Info,
    Warn,
    Error
};

void Init(const std::filesystem::path& logPath, size_t maxRotations = 5);
void Shutdown();
void Flush();
std::filesystem::path GetLogPath();

void Log(Level lvl, const char* module, std::string_view msg);

inline void Info(const char* module, std::string_view msg) { Log(Level::Info, module, msg); }
inline void Warn(const char* module, std::string_view msg) { Log(Level::Warn, module, msg); }
inline void Error(const char* module, std::string_view msg) { Log(Level::Error, module, msg); }

void LogSystemBanner(const std::string& appVersion,
                     const std::string& gpuDesc,
                     bool isWarp,
                     const std::filesystem::path& rootDir);

void WriteCrashReport(void* exceptionPointers,
                      const std::filesystem::path& fallbackCrashLogPath);

} // namespace mcl::core::log
