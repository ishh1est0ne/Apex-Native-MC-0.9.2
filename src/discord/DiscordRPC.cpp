#include "discord/DiscordRPC.h"
#include "core/WinHandles.h"
#include "i18n/I18n.h"

#if __has_include("DiscordConfig.h")
#include "DiscordConfig.h"
#else
namespace mcl::discord_config {
inline constexpr const char* kApplicationId = "";
inline constexpr const char* kLargeImageKey = "";
inline constexpr const char* kLargeImageText = "Apex Native MC";
} // namespace mcl::discord_config
#endif

#include <nlohmann/json.hpp>

#include <windows.h>

#include <array>
#include <chrono>
#include <cstring>
#include <ctime>
#include <string_view>

namespace mcl::discord {

using json = nlohmann::json;

namespace {

constexpr uint8_t kXorKey = 0xA7u;

// Lightweight compile-time XOR wrapper so Discord ID / asset keys are not stored verbatim in binary
constexpr size_t CtStrLen(const char* s) noexcept {
    size_t n = 0;
    while (s && s[n] != '\0') ++n;
    return n;
}

template <size_t N>
struct ObfStr {
    std::array<uint8_t, N> data{};
    constexpr explicit ObfStr(const char* src) noexcept {
        for (size_t i = 0; i < N; ++i) {
            data[i] = static_cast<uint8_t>(static_cast<uint8_t>(src[i]) ^ static_cast<uint8_t>(kXorKey + (i * 13u)));
        }
    }
    std::string Decode() const {
        std::string out(N, '\0');
        for (size_t i = 0; i < N; ++i) {
            out[i] = static_cast<char>(data[i] ^ static_cast<uint8_t>(kXorKey + (i * 13u)));
        }
        return out;
    }
};

std::string GetConfiguredAppId() {
    static constexpr ObfStr<CtStrLen(discord_config::kApplicationId)> kEnc(discord_config::kApplicationId);
    return kEnc.Decode();
}

std::string GetConfiguredImageKey() {
    static constexpr ObfStr<CtStrLen(discord_config::kLargeImageKey)> kEnc(discord_config::kLargeImageKey);
    return kEnc.Decode();
}

std::string GetConfiguredImageText() {
    static constexpr ObfStr<CtStrLen(discord_config::kLargeImageText)> kEnc(discord_config::kLargeImageText);
    return kEnc.Decode();
}

constexpr uint32_t kOpHandshake = 0;
constexpr uint32_t kOpFrame = 1;
constexpr uint32_t kOpClose = 2;
constexpr uint32_t kOpPing = 3;
constexpr uint32_t kOpPong = 4;

bool WriteAll(HANDLE pipe, const void* data, size_t len) {
    const auto* ptr = static_cast<const uint8_t*>(data);
    size_t sent = 0;
    while (sent < len) {
        DWORD written = 0;
        if (!WriteFile(pipe, ptr + sent, static_cast<DWORD>(len - sent), &written, nullptr) || written == 0) {
            return false;
        }
        sent += written;
    }
    return true;
}

enum class PipeReadStatus {
    NoData,
    Frame,
    Broken
};

PipeReadStatus TryReadIncoming(HANDLE pipe, uint32_t& outOp, std::string& outBody) {
    DWORD avail = 0;
    if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr)) {
        return PipeReadStatus::Broken;
    }
    if (avail < 8) return PipeReadStatus::NoData;

    uint32_t header[2]{};
    DWORD readBytes = 0;
    if (!ReadFile(pipe, header, sizeof(header), &readBytes, nullptr) || readBytes != 8) {
        return PipeReadStatus::Broken;
    }
    outOp = header[0];
    const uint32_t payloadLen = header[1];
    if (payloadLen > 1024 * 1024) {
        return PipeReadStatus::Broken;
    }
    outBody.assign(payloadLen, '\0');
    size_t got = 0;
    while (got < payloadLen) {
        DWORD chunk = 0;
        if (!ReadFile(pipe, outBody.data() + got, static_cast<DWORD>(payloadLen - got), &chunk, nullptr) || chunk == 0) {
            return PipeReadStatus::Broken;
        }
        got += chunk;
    }
    return PipeReadStatus::Frame;
}

std::string ClampDiscordField(std::string s, size_t maxBytes = 120) {
    if (s.size() <= maxBytes) return s;
    size_t cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0u) == 0x80u) {
        --cut;
    }
    s.resize(cut);
    return s;
}

core::ScopedHandle ConnectDiscordPipe() {
    for (int i = 0; i < 10; ++i) {
        const std::wstring name = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
        HANDLE raw = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (raw != INVALID_HANDLE_VALUE) {
            return core::ScopedHandle(raw);
        }
    }
    return {};
}

} // namespace

std::string EncodeIpcPacket(uint32_t opcode, std::string_view jsonPayload) {
    const uint32_t len = static_cast<uint32_t>(jsonPayload.size());
    std::string packet(8 + len, '\0');
    std::memcpy(packet.data(), &opcode, sizeof(opcode));
    std::memcpy(packet.data() + 4, &len, sizeof(len));
    if (len > 0) {
        std::memcpy(packet.data() + 8, jsonPayload.data(), len);
    }
    return packet;
}

std::string BuildSetActivityJson(uint32_t pid, const Activity& activity, uint64_t nonce) {
    json act = json::object();
    if (!activity.details.empty()) {
        act["details"] = ClampDiscordField(activity.details);
    }
    if (!activity.state.empty()) {
        act["state"] = ClampDiscordField(activity.state);
    }
    if (activity.startTimestamp > 0) {
        act["timestamps"] = json{{"start", activity.startTimestamp}};
    }
    if (!activity.largeImageKey.empty()) {
        json assets = json{{"large_image", activity.largeImageKey}};
        if (!activity.largeImageText.empty()) {
            assets["large_text"] = ClampDiscordField(activity.largeImageText);
        }
        act["assets"] = std::move(assets);
    }

    json payload{
        {"cmd", "SET_ACTIVITY"},
        {"args", json{
            {"pid", pid},
            {"activity", act}
        }},
        {"nonce", std::to_string(nonce)}
    };
    return payload.dump();
}

bool IsReadyDispatchFrame(std::string_view jsonBody) {
    try {
        const json parsed = json::parse(jsonBody, nullptr, false);
        if (!parsed.is_object()) return false;
        const auto it = parsed.find("evt");
        return it != parsed.end() && it->is_string() && it->get<std::string>() == "READY";
    } catch (...) {
        return false;
    }
}

DiscordRPC::~DiscordRPC() {
    Shutdown();
}

void DiscordRPC::Start() {
    if (running_.exchange(true)) return;
    {
        std::lock_guard lock(mutex_);
        sessionStartTime_ = static_cast<int64_t>(std::time(nullptr));
    }
    worker_ = std::jthread([this](std::stop_token st) { WorkerLoop(st); });
}

void DiscordRPC::Shutdown() {
    if (!running_.exchange(false)) return;
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }
    connected_.store(false, std::memory_order_release);
}

void DiscordRPC::Configure(bool enabled, const std::string& appIdOverride) {
    const std::string effectiveAppId = appIdOverride.empty()
        ? GetConfiguredAppId()
        : appIdOverride;

    bool changed = false;
    {
        std::lock_guard lock(mutex_);
        if (appId_ != effectiveAppId) {
            appId_ = effectiveAppId;
            changed = true;
        }
    }
    const bool prevEnabled = enabled_.exchange(enabled, std::memory_order_release);
    if (prevEnabled != enabled || changed) {
        reconnectNeeded_.store(true, std::memory_order_release);
        dirty_.store(true, std::memory_order_release);
    }
}

void DiscordRPC::SetLauncherActivity(const std::string& instanceName,
                                     const std::string& loaderAndVersion) {
    std::lock_guard lock(mutex_);
    currentActivity_.details = i18n::Tr("Выбирает сборку", "Browsing modpacks");
    if (!instanceName.empty()) {
        currentActivity_.state = instanceName + " • " + loaderAndVersion;
    } else {
        currentActivity_.state = i18n::Tr("Главное меню", "Main menu");
    }
    currentActivity_.startTimestamp = sessionStartTime_;
    currentActivity_.largeImageKey = GetConfiguredImageKey();
    currentActivity_.largeImageText = GetConfiguredImageText();
    hasActivity_ = true;
    dirty_.store(true, std::memory_order_release);
}

void DiscordRPC::SetPlayingActivity(const std::string& instanceName,
                                    const std::string& loaderAndVersion,
                                    uint64_t totalPlaytimeSeconds) {
    const uint64_t hours = totalPlaytimeSeconds / 3600;
    std::lock_guard lock(mutex_);
    currentActivity_.details = std::string(i18n::Tr("Играет в ", "Playing ")) + instanceName;
    currentActivity_.state = loaderAndVersion + " • " + std::to_string(hours) +
                             i18n::Tr(" ч. наиграно", "h played");
    currentActivity_.startTimestamp = static_cast<int64_t>(std::time(nullptr));
    currentActivity_.largeImageKey = GetConfiguredImageKey();
    currentActivity_.largeImageText = GetConfiguredImageText();
    hasActivity_ = true;
    dirty_.store(true, std::memory_order_release);
}

void DiscordRPC::ClearActivity() {
    std::lock_guard lock(mutex_);
    hasActivity_ = false;
    currentActivity_ = {};
    dirty_.store(true, std::memory_order_release);
}

void DiscordRPC::WorkerLoop(std::stop_token st) {
    try {
        core::ScopedHandle pipe;
        uint64_t nonce = 1;
        bool handshakeReady = false;
        auto handshakeSentAt = std::chrono::steady_clock::now();
        auto nextConnectAttempt = std::chrono::steady_clock::now();

        const auto closePipe = [&]() {
            if (pipe) {
                const std::string closePkt = EncodeIpcPacket(kOpClose, "{}");
                WriteAll(pipe.get(), closePkt.data(), closePkt.size());
                pipe.reset();
            }
            handshakeReady = false;
            connected_.store(false, std::memory_order_release);
        };

        while (!st.stop_requested()) {
            try {
                const bool wantEnabled = enabled_.load(std::memory_order_acquire);
                std::string appIdCopy;
                Activity actCopy;
                bool hasActCopy = false;
                {
                    std::lock_guard lock(mutex_);
                    appIdCopy = appId_;
                    actCopy = currentActivity_;
                    hasActCopy = hasActivity_;
                }

                if (!wantEnabled || appIdCopy.empty()) {
                    if (pipe) closePipe();
                    reconnectNeeded_.store(false, std::memory_order_release);
                    std::this_thread::sleep_for(std::chrono::milliseconds(300));
                    continue;
                }

                if (reconnectNeeded_.exchange(false, std::memory_order_release) && pipe) {
                    closePipe();
                }

                if (!pipe) {
                    const auto now = std::chrono::steady_clock::now();
                    if (now >= nextConnectAttempt) {
                        pipe = ConnectDiscordPipe();
                        if (pipe) {
                            const std::string handshake = json{{"v", 1}, {"client_id", appIdCopy}}.dump();
                            const std::string pkt = EncodeIpcPacket(kOpHandshake, handshake);
                            if (WriteAll(pipe.get(), pkt.data(), pkt.size())) {
                                handshakeReady = false;
                                handshakeSentAt = now;
                            } else {
                                pipe.reset();
                                nextConnectAttempt = now + std::chrono::seconds(5);
                            }
                        } else {
                            nextConnectAttempt = now + std::chrono::seconds(10);
                        }
                    }
                }

                while (pipe) {
                    uint32_t op = 0;
                    std::string body;
                    const PipeReadStatus status = TryReadIncoming(pipe.get(), op, body);
                    if (status == PipeReadStatus::NoData) {
                        break;
                    }
                    if (status == PipeReadStatus::Broken) {
                        closePipe();
                        nextConnectAttempt = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                        break;
                    }
                    if (op == kOpPing) {
                        const std::string pong = EncodeIpcPacket(kOpPong, body);
                        if (!WriteAll(pipe.get(), pong.data(), pong.size())) {
                            closePipe();
                            nextConnectAttempt = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                            break;
                        }
                    } else if (op == kOpClose) {
                        closePipe();
                        nextConnectAttempt = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                        break;
                    } else if (op == kOpFrame) {
                        if (IsReadyDispatchFrame(body)) {
                            handshakeReady = true;
                            connected_.store(true, std::memory_order_release);
                            dirty_.store(true, std::memory_order_release);
                        }
                    }
                }

                if (pipe && !handshakeReady &&
                    (std::chrono::steady_clock::now() - handshakeSentAt) > std::chrono::seconds(8)) {
                    closePipe();
                    nextConnectAttempt = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                }

                if (pipe && handshakeReady && dirty_.exchange(false, std::memory_order_release)) {
                    std::string payload;
                    if (hasActCopy) {
                        payload = BuildSetActivityJson(GetCurrentProcessId(), actCopy, nonce++);
                    } else {
                        payload = json{
                            {"cmd", "SET_ACTIVITY"},
                            {"args", json{{"pid", GetCurrentProcessId()}}},
                            {"nonce", std::to_string(nonce++)}
                        }.dump();
                    }
                    const std::string pkt = EncodeIpcPacket(kOpFrame, payload);
                    if (!WriteAll(pipe.get(), pkt.data(), pkt.size())) {
                        closePipe();
                        nextConnectAttempt = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                    }
                }
            } catch (...) {
                closePipe();
                nextConnectAttempt = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            }

            const auto sleepMs = (pipe && !handshakeReady) ? 50 : 250;
            std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
        }

        closePipe();
    } catch (...) {
    }
}

} // namespace mcl::discord
