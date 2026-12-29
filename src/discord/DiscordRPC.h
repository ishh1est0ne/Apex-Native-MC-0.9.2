#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace mcl::discord {

struct Activity {
    std::string details;
    std::string state;
    int64_t startTimestamp = 0;
    std::string largeImageKey;
    std::string largeImageText;
};

// Pure helpers exposed for unit testing
std::string EncodeIpcPacket(uint32_t opcode, std::string_view jsonPayload);
std::string BuildSetActivityJson(uint32_t pid, const Activity& activity, uint64_t nonce);
bool IsReadyDispatchFrame(std::string_view jsonBody);

class DiscordRPC {
public:
    DiscordRPC() = default;
    ~DiscordRPC();

    DiscordRPC(const DiscordRPC&) = delete;
    DiscordRPC& operator=(const DiscordRPC&) = delete;

    void Start();
    void Shutdown();

    // Reads App ID & asset key from src/DiscordConfig.h (or appIdOverride if provided)
    void Configure(bool enabled, const std::string& appIdOverride = {});
    void SetLauncherActivity(const std::string& instanceName,
                             const std::string& loaderAndVersion);
    void SetPlayingActivity(const std::string& instanceName,
                            const std::string& loaderAndVersion,
                            uint64_t totalPlaytimeSeconds);
    void ClearActivity();

    bool IsConnected() const noexcept { return connected_.load(std::memory_order_acquire); }
    bool IsEnabled() const noexcept { return enabled_.load(std::memory_order_acquire); }

private:
    void WorkerLoop(std::stop_token st);

    std::atomic<bool> running_{false};
    std::atomic<bool> enabled_{false};
    std::atomic<bool> connected_{false};
    std::atomic<bool> dirty_{false};
    std::atomic<bool> reconnectNeeded_{false};

    mutable std::mutex mutex_;
    std::string appId_;
    Activity currentActivity_;
    bool hasActivity_ = false;
    int64_t sessionStartTime_ = 0;

    std::jthread worker_;
};

} // namespace mcl::discord
