#include "core/HttpClient.h"
#include "core/Encoding.h"
#include "core/Logger.h"
#include "core/WinHandles.h"
#include "i18n/I18n.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace mcl::core::http {

namespace {

// Shared process-wide WinHTTP session for automatic Keep-Alive / HTTP/2 connection pooling
HINTERNET GetSharedSession() {
    static std::mutex s_mutex;
    static HINTERNET s_session = nullptr;
    std::lock_guard lock(s_mutex);
    if (!s_session) {
        s_session = WinHttpOpen(
            L"MCLauncher-Native/1.0 (Windows NT 10.0; Win64; x64)",
            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
        if (s_session) {
            DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
            WinHttpSetOption(s_session, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));
#ifdef WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL
#ifdef WINHTTP_PROTOCOL_FLAG_HTTP2
            DWORD httpProtocol = WINHTTP_PROTOCOL_FLAG_HTTP2;
            WinHttpSetOption(s_session, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &httpProtocol, sizeof(httpProtocol));
#endif
#endif
#ifdef WINHTTP_OPTION_MAX_CONNS_PER_SERVER
            DWORD maxConns = 8;
            WinHttpSetOption(s_session, WINHTTP_OPTION_MAX_CONNS_PER_SERVER, &maxConns, sizeof(maxConns));
#endif
        }
    }
    return s_session;
}

std::string FormatWinHttpError(DWORD err, const std::wstring& host = {}) {
    wchar_t* msg = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                        FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_IGNORE_INSERTS;
    const HMODULE winhttpMod = GetModuleHandleW(L"winhttp.dll");
    const DWORD len = FormatMessageW(
        flags, winhttpMod, err, MAKELANGID(LANG_ENGLISH, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    std::string result;
    if (len > 0 && msg) {
        result = Trim(WideToUtf8(std::wstring_view(msg, len)));
        LocalFree(msg);
    } else {
        result = "WinHTTP error " + std::to_string(err);
    }
    if (!host.empty()) {
        return WideToUtf8(host) + ": " + result + " (code " + std::to_string(err) + ")";
    }
    return result;
}

struct ParsedUrl {
    bool valid = false;
    bool isHttps = false;
    INTERNET_PORT port = 0;
    std::wstring host;
    std::wstring pathAndQuery;
};

ParsedUrl CrackUrl(const std::string& url) {
    ParsedUrl out;
    const std::wstring wideUrl = Utf8ToWide(url);
    if (wideUrl.empty()) return out;

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = static_cast<DWORD>(-1);
    uc.dwHostNameLength = static_cast<DWORD>(-1);
    uc.dwUrlPathLength = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(wideUrl.c_str(), static_cast<DWORD>(wideUrl.size()), 0, &uc)) {
        return out;
    }

    if (uc.nScheme == INTERNET_SCHEME_HTTPS) {
        out.isHttps = true;
    } else if (uc.nScheme == INTERNET_SCHEME_HTTP) {
        out.isHttps = false;
    } else {
        return out;
    }

    out.port = uc.nPort;
    out.host.assign(uc.lpszHostName, uc.dwHostNameLength);
    out.pathAndQuery.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength > 0 && uc.lpszExtraInfo) {
        out.pathAndQuery.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }
    if (out.pathAndQuery.empty()) {
        out.pathAndQuery = L"/";
    }
    out.valid = true;
    return out;
}

HttpResult PerformRequest(const std::string& url,
                          const HttpOptions& options,
                          const std::filesystem::path* destFile,
                          DownloadProgressFn progressCb,
                          std::stop_token st) {
    HttpResult res;
    if (st.stop_requested()) {
        res.error = i18n::Tr("Операция отменена", "Operation canceled");
        return res;
    }

    const ParsedUrl parsed = CrackUrl(url);
    if (!parsed.valid) {
        res.error = std::string(i18n::Tr("Некорректный URL: ", "Invalid URL: ")) + url;
        return res;
    }

    HINTERNET session = GetSharedSession();
    if (!session) {
        res.error = FormatWinHttpError(GetLastError(), parsed.host);
        return res;
    }

    ScopedWinHttp connect(WinHttpConnect(session, parsed.host.c_str(), parsed.port, 0));
    if (!connect) {
        res.error = FormatWinHttpError(GetLastError(), parsed.host);
        return res;
    }

    const DWORD reqFlags = parsed.isHttps ? WINHTTP_FLAG_SECURE : 0;
    ScopedWinHttp request(WinHttpOpenRequest(
        connect.get(),
        L"GET",
        parsed.pathAndQuery.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        reqFlags));
    if (!request) {
        res.error = FormatWinHttpError(GetLastError(), parsed.host);
        return res;
    }

    WinHttpSetTimeouts(
        request.get(),
        options.timeoutMs,
        options.timeoutMs,
        options.timeoutMs,
        options.timeoutMs);

    if (!options.authToken.empty()) {
        const std::wstring bearer = L"Authorization: Bearer " + Utf8ToWide(options.authToken) + L"\r\n";
        WinHttpAddRequestHeaders(request.get(), bearer.c_str(), static_cast<DWORD>(bearer.size()),
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
        const std::wstring xAuth = L"X-Auth-Token: " + Utf8ToWide(options.authToken) + L"\r\n";
        WinHttpAddRequestHeaders(request.get(), xAuth.c_str(), static_cast<DWORD>(xAuth.size()),
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    if (!WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        res.error = FormatWinHttpError(GetLastError(), parsed.host);
        return res;
    }

    if (!WinHttpReceiveResponse(request.get(), nullptr)) {
        res.error = FormatWinHttpError(GetLastError(), parsed.host);
        return res;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    WinHttpQueryHeaders(request.get(),
                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX,
                        &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
    res.statusCode = static_cast<int>(statusCode);

    if (statusCode < 200 || statusCode >= 300) {
        res.error = "HTTP " + std::to_string(statusCode) + " (" + url + ")";
        return res;
    }

    uint64_t contentLength = 0;
    wchar_t clBuf[64]{};
    DWORD clSize = sizeof(clBuf);
    if (WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_CONTENT_LENGTH,
                            WINHTTP_HEADER_NAME_BY_INDEX, clBuf, &clSize, WINHTTP_NO_HEADER_INDEX)) {
        contentLength = std::wcstoull(clBuf, nullptr, 10);
    }

    std::filesystem::path partPath;
    std::ofstream outFile;
    if (destFile) {
        std::error_code ec;
        if (destFile->has_parent_path()) {
            std::filesystem::create_directories(destFile->parent_path(), ec);
        }
        partPath = *destFile;
        partPath += L".part";
        outFile.open(partPath, std::ios::binary | std::ios::trunc);
        if (!outFile.is_open()) {
            res.error = std::string(i18n::Tr("Не удалось открыть файл для записи: ", "Failed to open file for writing: ")) + PathToUtf8(partPath);
            return res;
        }
    }

    uint64_t downloaded = 0;
    std::vector<char> buffer(64 * 1024);

    for (;;) {
        if (st.stop_requested()) {
            if (outFile.is_open()) {
                outFile.close();
                std::error_code ec;
                std::filesystem::remove(partPath, ec);
            }
            res.error = i18n::Tr("Операция отменена", "Operation canceled");
            return res;
        }

        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &available)) {
            if (outFile.is_open()) {
                outFile.close();
                std::error_code ec;
                std::filesystem::remove(partPath, ec);
            }
            res.error = FormatWinHttpError(GetLastError(), parsed.host);
            return res;
        }
        if (available == 0) {
            break;
        }

        const DWORD toRead = std::min<DWORD>(available, static_cast<DWORD>(buffer.size()));
        DWORD bytesRead = 0;
        if (!WinHttpReadData(request.get(), buffer.data(), toRead, &bytesRead)) {
            if (outFile.is_open()) {
                outFile.close();
                std::error_code ec;
                std::filesystem::remove(partPath, ec);
            }
            res.error = FormatWinHttpError(GetLastError(), parsed.host);
            return res;
        }
        if (bytesRead == 0) {
            break;
        }

        if (destFile) {
            outFile.write(buffer.data(), bytesRead);
            if (!outFile) {
                outFile.close();
                std::error_code ec;
                std::filesystem::remove(partPath, ec);
                res.error = std::string(i18n::Tr("Ошибка записи в файл: ", "File write error: ")) + PathToUtf8(partPath);
                return res;
            }
        } else {
            res.body.append(buffer.data(), bytesRead);
        }

        downloaded += bytesRead;
        if (progressCb) {
            progressCb(downloaded, contentLength);
        }
    }

    if (destFile) {
        outFile.flush();
        outFile.close();
        if (!MoveFileExW(partPath.c_str(), destFile->c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            const DWORD err = GetLastError();
            std::error_code ec;
            std::filesystem::remove(partPath, ec);
            res.error = std::string(i18n::Tr("Не удалось переместить файл: ", "Failed to move file: ")) + FormatWinHttpError(err);
            return res;
        }
    }

    res.ok = true;
    return res;
}

HttpResult ExecuteWithRetry(const std::string& url,
                            const HttpOptions& options,
                            const std::filesystem::path* destFile,
                            DownloadProgressFn progressCb,
                            std::stop_token st) {
    HttpResult lastRes;
    const int attempts = std::max(1, options.maxRetries + 1);
    for (int i = 0; i < attempts; ++i) {
        lastRes = PerformRequest(url, options, destFile, progressCb, st);
        if (lastRes.ok || st.stop_requested()) {
            return lastRes;
        }
        // Do not retry client errors (except 429)
        if (lastRes.statusCode >= 400 && lastRes.statusCode < 500 && lastRes.statusCode != 429) {
            return lastRes;
        }
        if (i + 1 < attempts) {
            const int delayMs = std::min(8000, 500 * (1 << i));
            core::log::Warn("HTTP", "Attempt " + std::to_string(i + 1) + "/" + std::to_string(attempts) +
                                        " failed (" + std::to_string(lastRes.statusCode) + ") for " + url +
                                        ": " + lastRes.error + " | retry in " + std::to_string(delayMs) + "ms");
            for (int ms = 0; ms < delayMs && !st.stop_requested(); ms += 50) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        } else {
            core::log::Error("HTTP", "Final failure (" + std::to_string(lastRes.statusCode) + ") for " +
                                         url + ": " + lastRes.error);
        }
    }
    return lastRes;
}

} // namespace

HttpResult GetString(const std::string& url, const HttpOptions& options, std::stop_token st) {
    return ExecuteWithRetry(url, options, nullptr, {}, st);
}

HttpResult DownloadFile(const std::string& url,
                        const std::filesystem::path& destPath,
                        DownloadProgressFn progressCb,
                        const HttpOptions& options,
                        std::stop_token st) {
    return ExecuteWithRetry(url, options, &destPath, std::move(progressCb), st);
}

} // namespace mcl::core::http
