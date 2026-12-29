#pragma once

#include "config/Config.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mcl::launcher {

struct LaunchOptions {
    config::LauncherConfig launcherConfig;
    config::InstanceConfig instance;
    std::filesystem::path sharedDir;
    std::filesystem::path instanceDir;
};

struct LaunchCommand {
    std::string executable;
    std::vector<std::string> args;
    std::wstring fullCommandLine;
    std::string offlineUuid;
};

struct GameExitInfo {
    std::string instanceId;
    uint32_t exitCode = 0;
    uint64_t durationSeconds = 0;
    bool crashed = false;
    bool launchFailed = false;
    std::string error;
};

std::vector<std::string> SanitizeJvmArgs(std::vector<std::string> args);

LaunchCommand BuildLaunchCommand(const LaunchOptions& opts,
                                 const nlohmann::json& versionJson);

class GameLauncher {
public:
    GameLauncher() = default;
    ~GameLauncher();

    GameLauncher(const GameLauncher&) = delete;
    GameLauncher& operator=(const GameLauncher&) = delete;

    bool IsGameRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    std::string RunningInstanceId() const;
    uint64_t CurrentSessionSeconds() const;

    bool StartGame(const LaunchOptions& opts,
                   const nlohmann::json& versionJson,
                   std::function<void()> onStarted = {},
                   std::function<void(const GameExitInfo&)> onExited = {},
                   std::function<void()> onGameWindowVisible = {});

    void TerminateRunningGame();
    void WaitAndShutdown();

private:
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> sessionStartEpoch_{0};
    std::atomic<bool> killRequested_{false};

    mutable std::mutex mutex_;
    std::string runningInstanceId_;
    std::jthread monitorThread_;
};

} // namespace mcl::launcher
