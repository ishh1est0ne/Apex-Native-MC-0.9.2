#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mcl::net {

struct NetworkAdapterInfo {
    std::string label; // e.g. "Tailscale — 100.121.112.61"
    std::string ip;
    std::string kind;  // "Tailscale", "Radmin VPN", "ZeroTier", "LAN", "Other"
    int priority = 10; // lower = better suggestion
};

struct ShareServerStats {
    bool running = false;
    int port = 8080;
    uint64_t requestsServed = 0;
    uint64_t bytesSent = 0;
    size_t activeClients = 0;
    std::filesystem::path rootDir;
};

std::vector<NetworkAdapterInfo> DetectNetworkAdapters();
bool OpenFirewallPortElevated(int port);

class PackShareServer {
public:
    PackShareServer() = default;
    ~PackShareServer();

    PackShareServer(const PackShareServer&) = delete;
    PackShareServer& operator=(const PackShareServer&) = delete;

    bool Start(const std::filesystem::path& rootDir,
               int port,
               const std::string& authToken,
               std::string& outError,
               const std::filesystem::path& manifestOverride = {},
               const std::vector<std::string>& allowedDirs = {});
    void Stop();

    bool IsRunning() const { return running_.load(std::memory_order_acquire); }
    int ActivePort() const { return activePort_.load(std::memory_order_acquire); }
    ShareServerStats GetStats() const;

private:
    void AcceptLoop(std::stop_token st);
    void HandleClient(uintptr_t rawSocket);

    std::atomic<bool> running_{false};
    std::atomic<int> activePort_{0};
    std::atomic<uint64_t> requestsServed_{0};
    std::atomic<uint64_t> bytesSent_{0};
    std::atomic<size_t> activeClients_{0};

    mutable std::mutex mutex_;
    std::filesystem::path rootDir_;
    std::filesystem::path manifestOverride_;
    std::vector<std::string> allowedDirs_;
    std::string authToken_;
    uintptr_t listenSocket_ = static_cast<uintptr_t>(~uintptr_t{0});
    std::jthread acceptThread_;
};

} // namespace mcl::net
