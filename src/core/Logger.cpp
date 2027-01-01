#include "core/Logger.h"
#include "core/Encoding.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>

namespace mcl::core::log {

namespace fs = std::filesystem;

namespace {

std::mutex g_logMutex;
std::ofstream g_logFile;
fs::path g_logPath;
bool g_initialized = false;

std::string FormatNowTimestamp() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;
    const std::time_t tt = system_clock::to_time_t(now);
    std::tm tmBuf{};
    localtime_s(&tmBuf, &tt);
    char buf[40]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d.%03lld",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec,
                  static_cast<long long>(ms.count()));
    return buf;
}

const char* LevelTag(Level lvl) {
    switch (lvl) {
        case Level::Info:  return "INFO ";
        case Level::Warn:  return "WARN ";
        case Level::Error: return "ERROR";
    }
    return "INFO ";
}

fs::path RotatedPath(const fs::path& base, size_t index) {
    const fs::path stem = base.stem();
    const fs::path ext = base.extension();
    return base.parent_path() / (stem.wstring() + L"." + std::to_wstring(index) + ext.wstring());
}

std::string DetectWindowsVersionString() {
    struct RtlOsVersionInfoExW {
        ULONG dwOSVersionInfoSize;
        ULONG dwMajorVersion;
        ULONG dwMinorVersion;
        ULONG dwBuildNumber;
        ULONG dwPlatformId;
        WCHAR szCSDVersion[128];
        USHORT wServicePackMajor;
        USHORT wServicePackMinor;
        USHORT wSuiteMask;
        UCHAR wProductType;
        UCHAR wReserved;
    };
    using RtlGetVersionFn = LONG(WINAPI*)(RtlOsVersionInfoExW*);

    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll) {
        auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (fn) {
            RtlOsVersionInfoExW info{};
            info.dwOSVersionInfoSize = sizeof(info);
            if (fn(&info) == 0) {
                std::string name;
                if (info.dwMajorVersion == 10 && info.dwBuildNumber >= 22000) {
                    name = "Windows 11";
                } else {
                    name = "Windows " + std::to_string(info.dwMajorVersion) + "." + std::to_string(info.dwMinorVersion);
                }
                char buf[128]{};
                std::snprintf(buf, sizeof(buf), "%s (Build %lu)", name.c_str(), info.dwBuildNumber);
                return buf;
            }
        }
    }
    return "Windows (unknown build)";
}

} // namespace

void Init(const fs::path& logPath, size_t maxRotations) {
    std::lock_guard lock(g_logMutex);
    if (g_logFile.is_open()) {
        g_logFile.flush();
        g_logFile.close();
    }
    g_logPath = logPath;
    g_initialized = false;

    if (logPath.empty()) return;

    std::error_code ec;
    if (logPath.has_parent_path()) {
        fs::create_directories(logPath.parent_path(), ec);
    }

    if (maxRotations > 1 && fs::is_regular_file(logPath, ec)) {
        const size_t keep = maxRotations - 1;
        fs::remove(RotatedPath(logPath, keep), ec);
        for (size_t i = keep; i > 1; --i) {
            const fs::path src = RotatedPath(logPath, i - 1);
            const fs::path dst = RotatedPath(logPath, i);
            if (fs::is_regular_file(src, ec)) {
                fs::rename(src, dst, ec);
            }
        }
        fs::rename(logPath, RotatedPath(logPath, 1), ec);
    }

    g_logFile.open(logPath, std::ios::binary | std::ios::trunc);
    if (g_logFile.is_open()) {
        g_initialized = true;
    }
}

void Shutdown() {
    std::lock_guard lock(g_logMutex);
    if (g_logFile.is_open()) {
        g_logFile.flush();
        g_logFile.close();
    }
    g_initialized = false;
}

void Flush() {
    std::lock_guard lock(g_logMutex);
    if (g_logFile.is_open()) {
        g_logFile.flush();
    }
}

fs::path GetLogPath() {
    std::lock_guard lock(g_logMutex);
    return g_logPath;
}

void Log(Level lvl, const char* module, std::string_view msg) {
    std::lock_guard lock(g_logMutex);
    if (!g_initialized || !g_logFile.is_open()) return;

    const std::string line = "[" + FormatNowTimestamp() + "] [" + LevelTag(lvl) + "] [" +
                             (module ? module : "Core") + "] " + std::string(msg) + "\r\n";
    g_logFile.write(line.data(), static_cast<std::streamsize>(line.size()));
    if (lvl != Level::Info) {
        g_logFile.flush();
    }
}

void LogSystemBanner(const std::string& appVersion,
                     const std::string& gpuDesc,
                     bool isWarp,
                     const fs::path& rootDir) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);

    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);
    const unsigned long long totalMb = ms.ullTotalPhys / (1024ULL * 1024ULL);
    const unsigned long long availMb = ms.ullAvailPhys / (1024ULL * 1024ULL);

    const int screenW = GetSystemMetrics(SM_CXSCREEN);
    const int screenH = GetSystemMetrics(SM_CYSCREEN);
    UINT dpi = 96;
    if (HDC hdc = GetDC(nullptr)) {
        dpi = static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX));
        ReleaseDC(nullptr, hdc);
    }

    Info("Boot", "============================================================");
    Info("Boot", "Apex Native MC " + appVersion + " starting");
    Info("Boot", "OS: " + DetectWindowsVersionString() + " | CRT: static /MT");
    Info("Boot", "CPU threads: " + std::to_string(si.dwNumberOfProcessors) +
                     " | RAM: " + std::to_string(availMb) + " MB free / " +
                     std::to_string(totalMb) + " MB total");
    Info("Boot", "Display: " + std::to_string(screenW) + "x" + std::to_string(screenH) +
                     " @ " + std::to_string(dpi) + " DPI");
    Info("Boot", "DX11 GPU: " + (gpuDesc.empty() ? std::string("unknown") : gpuDesc) +
                     (isWarp ? " [WARP software]" : " [Hardware]"));
    Info("Boot", "Root dir: " + PathToUtf8(rootDir));
    Info("Boot", "============================================================");
    Flush();
}

void WriteCrashReport(void* exceptionPointers, const fs::path& fallbackCrashLogPath) {
    auto* ep = static_cast<EXCEPTION_POINTERS*>(exceptionPointers);
    const HMODULE selfMod = GetModuleHandleW(nullptr);
    const uintptr_t base = reinterpret_cast<uintptr_t>(selfMod);

    std::ostringstream oss;
    oss << "Apex Native MC native crash report\r\n";
    oss << "Time: " << FormatNowTimestamp() << "\r\n";
    if (ep && ep->ExceptionRecord) {
        const DWORD code = ep->ExceptionRecord->ExceptionCode;
        const uintptr_t addr = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);
        char hdr[192]{};
        std::snprintf(hdr, sizeof(hdr),
                      "ExceptionCode: 0x%08lX\r\nAddress: 0x%llX\r\nOffset: 0x%llX\r\n",
                      code,
                      static_cast<unsigned long long>(addr),
                      static_cast<unsigned long long>(addr >= base ? (addr - base) : 0));
        oss << hdr;
    } else {
        oss << "Reason: std::terminate or unhandled non-SEH exception\r\n";
    }

    void* frames[32]{};
    const USHORT frameCount = CaptureStackBackTrace(0, 32, frames, nullptr);
    oss << "Stack backtrace (" << frameCount << " frames):\r\n";
    for (USHORT i = 0; i < frameCount; ++i) {
        const uintptr_t ip = reinterpret_cast<uintptr_t>(frames[i]);
        char line[128]{};
        std::snprintf(line, sizeof(line), "  [%02u] 0x%llX (mod+0x%llX)\r\n",
                      static_cast<unsigned>(i),
                      static_cast<unsigned long long>(ip),
                      static_cast<unsigned long long>(ip >= base ? (ip - base) : 0));
        oss << line;
    }

    const std::string report = oss.str();

    // Write directly to fallback crash log using Win32 API (allocation-safe)
    if (!fallbackCrashLogPath.empty()) {
        HANDLE h = CreateFileW(fallbackCrashLogPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(h, report.data(), static_cast<DWORD>(report.size()), &written, nullptr);
            CloseHandle(h);
        }
    }

    // Best-effort append to active rotating log
    if (g_initialized && g_logFile.is_open()) {
        const std::string entry = "[" + FormatNowTimestamp() + "] [ERROR] [Crash]\r\n" + report + "\r\n";
        g_logFile.write(entry.data(), static_cast<std::streamsize>(entry.size()));
        g_logFile.flush();
    }
}

} // namespace mcl::core::log
