#pragma once

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <objbase.h>

#include <utility>

namespace mcl::core {

class ScopedHandle {
public:
    ScopedHandle() noexcept = default;
    explicit ScopedHandle(HANDLE h) noexcept : handle_(h) {}
    ~ScopedHandle() noexcept { reset(); }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    ScopedHandle(ScopedHandle&& other) noexcept : handle_(other.release()) {}
    ScopedHandle& operator=(ScopedHandle&& other) noexcept {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    HANDLE get() const noexcept { return handle_; }
    explicit operator bool() const noexcept {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }

    HANDLE release() noexcept {
        return std::exchange(handle_, nullptr);
    }

    void reset(HANDLE h = nullptr) noexcept {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
        handle_ = h;
    }

private:
    HANDLE handle_ = nullptr;
};

class ScopedWinHttp {
public:
    ScopedWinHttp() noexcept = default;
    explicit ScopedWinHttp(HINTERNET h) noexcept : handle_(h) {}
    ~ScopedWinHttp() noexcept { reset(); }

    ScopedWinHttp(const ScopedWinHttp&) = delete;
    ScopedWinHttp& operator=(const ScopedWinHttp&) = delete;

    ScopedWinHttp(ScopedWinHttp&& other) noexcept : handle_(other.release()) {}
    ScopedWinHttp& operator=(ScopedWinHttp&& other) noexcept {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    HINTERNET get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr; }

    HINTERNET release() noexcept {
        return std::exchange(handle_, nullptr);
    }

    void reset(HINTERNET h = nullptr) noexcept {
        if (handle_ != nullptr) {
            WinHttpCloseHandle(handle_);
        }
        handle_ = h;
    }

private:
    HINTERNET handle_ = nullptr;
};

class ScopedBCryptAlg {
public:
    ScopedBCryptAlg() noexcept = default;
    explicit ScopedBCryptAlg(BCRYPT_ALG_HANDLE h) noexcept : handle_(h) {}
    ~ScopedBCryptAlg() noexcept { reset(); }

    ScopedBCryptAlg(const ScopedBCryptAlg&) = delete;
    ScopedBCryptAlg& operator=(const ScopedBCryptAlg&) = delete;

    ScopedBCryptAlg(ScopedBCryptAlg&& other) noexcept : handle_(other.release()) {}
    ScopedBCryptAlg& operator=(ScopedBCryptAlg&& other) noexcept {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    BCRYPT_ALG_HANDLE get() const noexcept { return handle_; }
    BCRYPT_ALG_HANDLE* ptr() noexcept { return &handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr; }

    BCRYPT_ALG_HANDLE release() noexcept {
        return std::exchange(handle_, nullptr);
    }

    void reset(BCRYPT_ALG_HANDLE h = nullptr) noexcept {
        if (handle_ != nullptr) {
            BCryptCloseAlgorithmProvider(handle_, 0);
        }
        handle_ = h;
    }

private:
    BCRYPT_ALG_HANDLE handle_ = nullptr;
};

class ScopedBCryptHash {
public:
    ScopedBCryptHash() noexcept = default;
    explicit ScopedBCryptHash(BCRYPT_HASH_HANDLE h) noexcept : handle_(h) {}
    ~ScopedBCryptHash() noexcept { reset(); }

    ScopedBCryptHash(const ScopedBCryptHash&) = delete;
    ScopedBCryptHash& operator=(const ScopedBCryptHash&) = delete;

    ScopedBCryptHash(ScopedBCryptHash&& other) noexcept : handle_(other.release()) {}
    ScopedBCryptHash& operator=(ScopedBCryptHash&& other) noexcept {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    BCRYPT_HASH_HANDLE get() const noexcept { return handle_; }
    BCRYPT_HASH_HANDLE* ptr() noexcept { return &handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr; }

    BCRYPT_HASH_HANDLE release() noexcept {
        return std::exchange(handle_, nullptr);
    }

    void reset(BCRYPT_HASH_HANDLE h = nullptr) noexcept {
        if (handle_ != nullptr) {
            BCryptDestroyHash(handle_);
        }
        handle_ = h;
    }

private:
    BCRYPT_HASH_HANDLE handle_ = nullptr;
};

class ScopedComInit {
public:
    explicit ScopedComInit(DWORD coInit = COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE) noexcept {
        const HRESULT hr = CoInitializeEx(nullptr, coInit);
        initialized_ = (hr == S_OK || hr == S_FALSE);
    }
    ~ScopedComInit() noexcept {
        if (initialized_) {
            CoUninitialize();
        }
    }

    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;

    bool ok() const noexcept { return initialized_; }

private:
    bool initialized_ = false;
};

} // namespace mcl::core
