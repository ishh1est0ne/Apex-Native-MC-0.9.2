#include "net/PackShareServer.h"
#include "core/Encoding.h"
#include "core/Logger.h"
#include "i18n/I18n.h"
#include "sync/SyncManager.h"

// Strict include order: Winsock2 before Windows.h
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <sstream>
#include <vector>

namespace mcl::net {

namespace fs = std::filesystem;

namespace {

std::mutex g_wsaMutex;
int g_wsaRefCount = 0;

bool AcquireWsa() {
    std::lock_guard lock(g_wsaMutex);
    if (g_wsaRefCount == 0) {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            return false;
        }
    }
    ++g_wsaRefCount;
    return true;
}

void ReleaseWsa() {
    std::lock_guard lock(g_wsaMutex);
    if (g_wsaRefCount > 0) {
        --g_wsaRefCount;
        if (g_wsaRefCount == 0) {
            WSACleanup();
        }
    }
}

struct ScopedSocket {
    SOCKET s = INVALID_SOCKET;
    explicit ScopedSocket(SOCKET sock = INVALID_SOCKET) : s(sock) {}
    ~ScopedSocket() {
        if (s != INVALID_SOCKET) {
            closesocket(s);
        }
    }
    ScopedSocket(const ScopedSocket&) = delete;
    ScopedSocket& operator=(const ScopedSocket&) = delete;
    SOCKET release() {
        SOCKET tmp = s;
        s = INVALID_SOCKET;
        return tmp;
    }
};

std::string UrlDecode(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            const int hi = hexVal(in[i + 1]);
            const int lo = hexVal(in[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(in[i]);
    }
    return out;
}

std::string GuessContentType(const fs::path& p) {
    const std::string ext = core::ToLowerAscii(core::PathToUtf8(p.extension()));
    if (ext == ".json" || ext == ".mcmeta") return "application/json; charset=utf-8";
    if (ext == ".txt" || ext == ".toml" || ext == ".cfg" || ext == ".properties" || ext == ".ini") {
        return "text/plain; charset=utf-8";
    }
    return "application/octet-stream";
}

bool SendAll(SOCKET s, const char* data, size_t len, std::atomic<uint64_t>* byteCounter = nullptr) {
    size_t sent = 0;
    while (sent < len) {
        const int chunk = send(s, data + sent, static_cast<int>(std::min<size_t>(len - sent, 65536)), 0);
        if (chunk <= 0) return false;
        sent += static_cast<size_t>(chunk);
        if (byteCounter) {
            byteCounter->fetch_add(static_cast<uint64_t>(chunk), std::memory_order_relaxed);
        }
    }
    return true;
}

void SendSimpleResponse(SOCKET s, int code, const char* statusText, const std::string& body) {
    std::ostringstream oss;
    oss << "HTTP/1.1 " << code << " " << statusText << "\r\n"
        << "Content-Type: text/plain; charset=utf-8\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n\r\n"
        << body;
    const std::string resp = oss.str();
    (void)SendAll(s, resp.data(), resp.size(), nullptr);
}

std::string ExtractHeaderValue(const std::string& headers, const std::string& lowerName) {
    std::istringstream iss(headers);
    std::string line;
    // skip request line
    std::getline(iss, line);
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string name = core::ToLowerAscii(core::Trim(line.substr(0, colon)));
        if (name == lowerName) {
            return core::Trim(line.substr(colon + 1));
        }
    }
    return {};
}

} // namespace

std::vector<NetworkAdapterInfo> DetectNetworkAdapters() {
    std::vector<NetworkAdapterInfo> out;
    ULONG bufSize = 16 * 1024;
    std::vector<uint8_t> buf(bufSize);

    ULONG ret = GetAdaptersAddresses(
        AF_INET,
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
        nullptr,
        reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()),
        &bufSize);

    if (ret == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufSize);
        ret = GetAdaptersAddresses(
            AF_INET,
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
            nullptr,
            reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()),
            &bufSize);
    }

    if (ret != NO_ERROR) {
        return out;
    }

    for (auto* aa = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); aa != nullptr; aa = aa->Next) {
        if (aa->OperStatus != IfOperStatusUp) continue;
        if (aa->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;

        const std::string friendly = aa->FriendlyName ? core::WideToUtf8(aa->FriendlyName) : "";
        const std::string desc = aa->Description ? core::WideToUtf8(aa->Description) : "";
        const std::string metaLower = core::ToLowerAscii(friendly + " " + desc);

        for (auto* ua = aa->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
            if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
            const unsigned char* b = reinterpret_cast<const unsigned char*>(&sin->sin_addr);
            if (b[0] == 127) continue;
            if (b[0] == 169 && b[1] == 254) continue; // APIPA link-local

            char ipBuf[INET_ADDRSTRLEN]{};
            if (!inet_ntop(AF_INET, &sin->sin_addr, ipBuf, sizeof(ipBuf))) continue;
            const std::string ipStr(ipBuf);

            std::string kind = "Other";
            int priority = 5;

            if (metaLower.find("tailscale") != std::string::npos ||
                (b[0] == 100 && b[1] >= 64 && b[1] <= 127)) {
                kind = "Tailscale";
                priority = 1;
            } else if (metaLower.find("radmin") != std::string::npos || b[0] == 26) {
                kind = "Radmin VPN";
                priority = 2;
            } else if (metaLower.find("zerotier") != std::string::npos) {
                kind = "ZeroTier";
                priority = 3;
            } else if (b[0] == 192 && b[1] == 168) {
                kind = "LAN";
                priority = 4;
            } else if (b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] <= 31)) {
                kind = "LAN";
                priority = 4;
            }

            // Skip duplicates
            bool exists = false;
            for (const auto& cur : out) {
                if (cur.ip == ipStr) {
                    exists = true;
                    break;
                }
            }
            if (exists) continue;

            NetworkAdapterInfo info;
            info.ip = ipStr;
            info.kind = kind;
            info.priority = priority;
            info.label = (kind == "Other" && !friendly.empty() ? friendly : kind) + " — " + ipStr;
            out.push_back(std::move(info));
        }
    }

    std::sort(out.begin(), out.end(), [](const NetworkAdapterInfo& a, const NetworkAdapterInfo& b) {
        if (a.priority != b.priority) return a.priority < b.priority;
        return a.ip < b.ip;
    });

    return out;
}

bool OpenFirewallPortElevated(int port) {
    if (port <= 0 || port > 65535) return false;
    const std::wstring ruleArgs =
        L"advfirewall firewall add rule name=\"Apex Native MC Pack Server (" +
        std::to_wstring(port) +
        L")\" dir=in action=allow protocol=TCP profile=private localport=" +
        std::to_wstring(port);

    core::log::Info("PackShare", "Requesting private-profile firewall rule for TCP port " + std::to_string(port));
    const HINSTANCE res = ShellExecuteW(nullptr, L"runas", L"netsh.exe", ruleArgs.c_str(), nullptr, SW_HIDE);
    return reinterpret_cast<INT_PTR>(res) > 32;
}

PackShareServer::~PackShareServer() {
    Stop();
}

bool PackShareServer::Start(const fs::path& rootDir,
                            int port,
                            const std::string& authToken,
                            std::string& outError,
                            const fs::path& manifestOverride,
                            const std::vector<std::string>& allowedDirs) {
    Stop();

    std::error_code ec;
    if (!fs::is_directory(rootDir, ec)) {
        outError = i18n::Tr("Папка раздачи не найдена", "Share directory not found");
        core::log::Error("PackShare", "Start failed: root dir missing: " + core::PathToUtf8(rootDir));
        return false;
    }

    if (!AcquireWsa()) {
        outError = i18n::Tr("Не удалось инициализировать WinSock2", "Failed to initialize WinSock2");
        core::log::Error("PackShare", "WSAStartup failed");
        return false;
    }

    ScopedSocket sock(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (sock.s == INVALID_SOCKET) {
        ReleaseWsa();
        outError = i18n::Tr("Не удалось создать сокет", "Failed to create socket");
        core::log::Error("PackShare", "socket() failed");
        return false;
    }

    BOOL reuse = TRUE;
    setsockopt(sock.s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<u_short>(std::clamp(port, 0, 65535)));

    if (bind(sock.s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        const int err = WSAGetLastError();
        ReleaseWsa();
        outError = std::string(i18n::Tr("Не удалось занять порт ", "Failed to bind port ")) +
                   std::to_string(port) + " (WSA " + std::to_string(err) + ")";
        core::log::Error("PackShare", "bind() failed on port " + std::to_string(port) + " WSA=" + std::to_string(err));
        return false;
    }

    if (listen(sock.s, SOMAXCONN) == SOCKET_ERROR) {
        const int err = WSAGetLastError();
        ReleaseWsa();
        outError = std::string(i18n::Tr("Ошибка listen (WSA ", "listen() failed (WSA ")) + std::to_string(err) + ")";
        core::log::Error("PackShare", "listen() failed WSA=" + std::to_string(err));
        return false;
    }

    sockaddr_in bound{};
    int boundLen = sizeof(bound);
    int actualPort = port;
    if (getsockname(sock.s, reinterpret_cast<sockaddr*>(&bound), &boundLen) == 0) {
        actualPort = ntohs(bound.sin_port);
    }

    std::vector<std::string> normAllowed;
    normAllowed.reserve(allowedDirs.size());
    for (const auto& d : allowedDirs) {
        std::string nd = core::ToLowerAscii(core::NormalizeRelPath(d));
        while (!nd.empty() && nd.back() == '/') nd.pop_back();
        if (!nd.empty() && core::IsSafeRelativePath(nd)) {
            normAllowed.push_back(std::move(nd));
        }
    }

    {
        std::lock_guard lock(mutex_);
        rootDir_ = rootDir;
        manifestOverride_ = manifestOverride;
        allowedDirs_ = std::move(normAllowed);
        authToken_ = core::Trim(authToken);
        listenSocket_ = static_cast<uintptr_t>(sock.release());
    }

    activePort_.store(actualPort, std::memory_order_release);
    requestsServed_.store(0, std::memory_order_release);
    bytesSent_.store(0, std::memory_order_release);
    running_.store(true, std::memory_order_release);

    core::log::Info("PackShare", "Started on port " + std::to_string(actualPort) +
                                     " | root=" + core::PathToUtf8(rootDir) +
                                     " | zeroCopy=" + std::string(!manifestOverride.empty() ? "true" : "false"));

    acceptThread_ = std::jthread([this](std::stop_token st) { AcceptLoop(st); });
    return true;
}

void PackShareServer::Stop() {
    SOCKET toClose = INVALID_SOCKET;
    {
        std::lock_guard lock(mutex_);
        if (listenSocket_ != static_cast<uintptr_t>(INVALID_SOCKET)) {
            toClose = static_cast<SOCKET>(listenSocket_);
            listenSocket_ = static_cast<uintptr_t>(INVALID_SOCKET);
        }
    }

    running_.store(false, std::memory_order_release);
    if (toClose != INVALID_SOCKET) {
        closesocket(toClose);
    }
    if (acceptThread_.joinable()) {
        acceptThread_.request_stop();
        acceptThread_.join();
    }
    activePort_.store(0, std::memory_order_release);
}

ShareServerStats PackShareServer::GetStats() const {
    ShareServerStats st;
    st.running = running_.load(std::memory_order_acquire);
    st.port = activePort_.load(std::memory_order_acquire);
    st.requestsServed = requestsServed_.load(std::memory_order_relaxed);
    st.bytesSent = bytesSent_.load(std::memory_order_relaxed);
    st.activeClients = activeClients_.load(std::memory_order_relaxed);
    std::lock_guard lock(mutex_);
    st.rootDir = rootDir_;
    return st;
}

void PackShareServer::AcceptLoop(std::stop_token st) {
    while (!st.stop_requested() && running_.load(std::memory_order_acquire)) {
        SOCKET ls = INVALID_SOCKET;
        {
            std::lock_guard lock(mutex_);
            ls = static_cast<SOCKET>(listenSocket_);
        }
        if (ls == INVALID_SOCKET) break;

        SOCKET client = accept(ls, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            if (!running_.load(std::memory_order_acquire) || st.stop_requested()) {
                break;
            }
            continue;
        }

        // Dispatch client worker (detached to prevent blocking accept loop on slow transfers)
        const uintptr_t raw = static_cast<uintptr_t>(client);
        activeClients_.fetch_add(1, std::memory_order_relaxed);
        std::thread([this, raw]() {
            HandleClient(raw);
            activeClients_.fetch_sub(1, std::memory_order_relaxed);
        }).detach();
    }

    running_.store(false, std::memory_order_release);
    ReleaseWsa();
}

void PackShareServer::HandleClient(uintptr_t rawSocket) {
    ScopedSocket sock(static_cast<SOCKET>(rawSocket));
    DWORD timeoutMs = 15000;
    setsockopt(sock.s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
    setsockopt(sock.s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

    std::string req;
    req.reserve(2048);
    char tmp[2048];
    while (req.find("\r\n\r\n") == std::string::npos && req.size() < 16384) {
        const int n = recv(sock.s, tmp, sizeof(tmp), 0);
        if (n <= 0) return;
        req.append(tmp, static_cast<size_t>(n));
    }

    const size_t lineEnd = req.find("\r\n");
    if (lineEnd == std::string::npos) {
        SendSimpleResponse(sock.s, 400, "Bad Request", "Invalid HTTP request");
        return;
    }

    std::istringstream firstLine(req.substr(0, lineEnd));
    std::string method, rawTarget;
    firstLine >> method >> rawTarget;
    if (method != "GET" && method != "HEAD") {
        SendSimpleResponse(sock.s, 405, "Method Not Allowed", "Only GET/HEAD supported");
        return;
    }

    fs::path rootCopy;
    fs::path manifestOverrideCopy;
    std::vector<std::string> allowedCopy;
    std::string tokenCopy;
    {
        std::lock_guard lock(mutex_);
        rootCopy = rootDir_;
        manifestOverrideCopy = manifestOverride_;
        allowedCopy = allowedDirs_;
        tokenCopy = authToken_;
    }

    if (!tokenCopy.empty()) {
        const std::string bearer = ExtractHeaderValue(req, "authorization");
        const std::string xTok = ExtractHeaderValue(req, "x-auth-token");
        const std::string expectedBearer = "Bearer " + tokenCopy;
        if (bearer != expectedBearer && xTok != tokenCopy) {
            core::log::Warn("PackShare", "401 Unauthorized request for " + rawTarget);
            SendSimpleResponse(sock.s, 401, "Unauthorized", "Invalid token");
            return;
        }
    }

    // Strip query string
    const size_t qPos = rawTarget.find('?');
    if (qPos != std::string::npos) {
        rawTarget = rawTarget.substr(0, qPos);
    }

    std::string decoded = UrlDecode(rawTarget);
    while (!decoded.empty() && decoded.front() == '/') decoded.erase(decoded.begin());
    if (decoded.empty()) decoded = "manifest.json";

    // Reject path traversal
    if (decoded.find('\\') != std::string::npos) {
        std::replace(decoded.begin(), decoded.end(), '\\', '/');
    }
    const std::string norm = core::NormalizeRelPath(decoded);
    if (norm.empty() || !core::IsSafeRelativePath(norm)) {
        core::log::Warn("PackShare", "403 Forbidden (unsafe path): " + decoded);
        SendSimpleResponse(sock.s, 403, "Forbidden", "Invalid path");
        return;
    }

    std::string effectiveRel = norm;
    if (effectiveRel.rfind("pack/", 0) == 0) {
        effectiveRel = effectiveRel.substr(5);
    }
    const std::string effectiveLower = core::ToLowerAscii(effectiveRel);

    std::error_code ec;
    fs::path target;

    if (effectiveLower == "manifest.json" && !manifestOverrideCopy.empty()) {
        target = manifestOverrideCopy;
    } else if (!allowedCopy.empty()) {
        if (sync::IsProtectedPath(effectiveRel)) {
            core::log::Warn("PackShare", "403 Forbidden (protected path): " + effectiveRel);
            SendSimpleResponse(sock.s, 403, "Forbidden", "Protected path");
            return;
        }
        bool inWhitelist = false;
        for (const auto& dir : allowedCopy) {
            if (effectiveLower.rfind(dir + "/", 0) == 0) {
                inWhitelist = true;
                break;
            }
        }
        if (!inWhitelist) {
            core::log::Warn("PackShare", "403 Forbidden (outside allowed dirs): " + effectiveRel);
            SendSimpleResponse(sock.s, 403, "Forbidden", "Path not allowed");
            return;
        }
        target = rootCopy / core::Utf8ToPath(effectiveRel);
    } else {
        target = rootCopy / core::Utf8ToPath(norm);
        // Legacy alias: accept both /pack/<file> and /<file> seamlessly
        if (!fs::is_regular_file(target, ec) && norm.rfind("pack/", 0) == 0) {
            const std::string stripped = norm.substr(5);
            if (!stripped.empty() && core::IsSafeRelativePath(stripped)) {
                const fs::path alt = rootCopy / core::Utf8ToPath(stripped);
                if (fs::is_regular_file(alt, ec)) {
                    target = alt;
                }
            }
        }
    }

    if (!fs::is_regular_file(target, ec)) {
        SendSimpleResponse(sock.s, 404, "Not Found", "File not found");
        return;
    }

    const uint64_t fileSize = fs::file_size(target, ec);
    if (ec) {
        SendSimpleResponse(sock.s, 500, "Internal Server Error", "Cannot stat file");
        return;
    }

    std::ifstream file(target, std::ios::binary);
    if (!file.is_open()) {
        SendSimpleResponse(sock.s, 500, "Internal Server Error", "Cannot open file");
        return;
    }

    std::ostringstream hdr;
    hdr << "HTTP/1.1 200 OK\r\n"
        << "Content-Type: " << GuessContentType(target) << "\r\n"
        << "Content-Length: " << fileSize << "\r\n"
        << "Cache-Control: no-cache\r\n"
        << "Connection: close\r\n\r\n";
    const std::string hdrStr = hdr.str();
    if (!SendAll(sock.s, hdrStr.data(), hdrStr.size(), nullptr)) return;

    if (method == "GET") {
        std::vector<char> buf(64 * 1024);
        while (file) {
            file.read(buf.data(), static_cast<std::streamsize>(buf.size()));
            const std::streamsize count = file.gcount();
            if (count <= 0) break;
            if (!SendAll(sock.s, buf.data(), static_cast<size_t>(count), &bytesSent_)) {
                return;
            }
        }
    }

    requestsServed_.fetch_add(1, std::memory_order_relaxed);
}

} // namespace mcl::net
