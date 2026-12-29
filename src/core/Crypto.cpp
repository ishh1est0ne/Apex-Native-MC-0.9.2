#include "core/Crypto.h"
#include "core/WinHandles.h"

#include <array>
#include <cstdio>
#include <fstream>
#include <vector>

namespace mcl::core::crypto {

namespace {

std::string BytesToHexLower(std::span<const uint8_t> bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(bytes.size() * 2);
    for (size_t i = 0; i < bytes.size(); ++i) {
        out[i * 2] = kHex[(bytes[i] >> 4) & 0x0F];
        out[i * 2 + 1] = kHex[bytes[i] & 0x0F];
    }
    return out;
}

std::vector<uint8_t> HashBytesRaw(LPCWSTR algId, std::span<const uint8_t> data) {
    ScopedBCryptAlg alg;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(alg.ptr(), algId, nullptr, 0))) {
        return {};
    }

    DWORD hashObjSize = 0;
    DWORD cbData = 0;
    if (!BCRYPT_SUCCESS(BCryptGetProperty(
            alg.get(), BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&hashObjSize), sizeof(hashObjSize), &cbData, 0))) {
        return {};
    }

    DWORD digestSize = 0;
    if (!BCRYPT_SUCCESS(BCryptGetProperty(
            alg.get(), BCRYPT_HASH_LENGTH,
            reinterpret_cast<PUCHAR>(&digestSize), sizeof(digestSize), &cbData, 0))) {
        return {};
    }

    std::vector<uint8_t> hashObj(hashObjSize);
    ScopedBCryptHash hash;
    if (!BCRYPT_SUCCESS(BCryptCreateHash(
            alg.get(), hash.ptr(), hashObj.data(), hashObjSize, nullptr, 0, 0))) {
        return {};
    }

    if (!data.empty()) {
        if (!BCRYPT_SUCCESS(BCryptHashData(
                hash.get(), const_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), 0))) {
            return {};
        }
    }

    std::vector<uint8_t> digest(digestSize);
    if (!BCRYPT_SUCCESS(BCryptFinishHash(hash.get(), digest.data(), digestSize, 0))) {
        return {};
    }
    return digest;
}

std::string HashFileHex(LPCWSTR algId, const std::filesystem::path& path, std::stop_token st) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return {};
    }

    ScopedBCryptAlg alg;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(alg.ptr(), algId, nullptr, 0))) {
        return {};
    }

    DWORD hashObjSize = 0;
    DWORD cbData = 0;
    if (!BCRYPT_SUCCESS(BCryptGetProperty(
            alg.get(), BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&hashObjSize), sizeof(hashObjSize), &cbData, 0))) {
        return {};
    }

    DWORD digestSize = 0;
    if (!BCRYPT_SUCCESS(BCryptGetProperty(
            alg.get(), BCRYPT_HASH_LENGTH,
            reinterpret_cast<PUCHAR>(&digestSize), sizeof(digestSize), &cbData, 0))) {
        return {};
    }

    std::vector<uint8_t> hashObj(hashObjSize);
    ScopedBCryptHash hash;
    if (!BCRYPT_SUCCESS(BCryptCreateHash(
            alg.get(), hash.ptr(), hashObj.data(), hashObjSize, nullptr, 0, 0))) {
        return {};
    }

    constexpr size_t kChunkSize = 64 * 1024;
    std::vector<char> buffer(kChunkSize);
    while (file) {
        if (st.stop_requested()) {
            return {};
        }
        file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = file.gcount();
        if (count > 0) {
            if (!BCRYPT_SUCCESS(BCryptHashData(
                    hash.get(), reinterpret_cast<PUCHAR>(buffer.data()), static_cast<ULONG>(count), 0))) {
                return {};
            }
        }
    }

    if (file.bad()) {
        return {};
    }

    std::vector<uint8_t> digest(digestSize);
    if (!BCRYPT_SUCCESS(BCryptFinishHash(hash.get(), digest.data(), digestSize, 0))) {
        return {};
    }
    return BytesToHexLower(digest);
}

} // namespace

std::string Sha1Bytes(std::span<const uint8_t> data) {
    return BytesToHexLower(HashBytesRaw(BCRYPT_SHA1_ALGORITHM, data));
}

std::string Sha1File(const std::filesystem::path& path, std::stop_token st) {
    return HashFileHex(BCRYPT_SHA1_ALGORITHM, path, st);
}

std::string Sha256Bytes(std::span<const uint8_t> data) {
    return BytesToHexLower(HashBytesRaw(BCRYPT_SHA256_ALGORITHM, data));
}

std::string Sha256File(const std::filesystem::path& path, std::stop_token st) {
    return HashFileHex(BCRYPT_SHA256_ALGORITHM, path, st);
}

std::string Md5Bytes(std::span<const uint8_t> data) {
    return BytesToHexLower(HashBytesRaw(BCRYPT_MD5_ALGORITHM, data));
}

std::string OfflineUuid(std::string_view playerName) {
    std::string input("OfflinePlayer:");
    input.append(playerName);
    std::vector<uint8_t> digest = HashBytesRaw(
        BCRYPT_MD5_ALGORITHM,
        std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(input.data()), input.size()));
    if (digest.size() != 16) {
        return "00000000-0000-3000-8000-000000000000";
    }

    // RFC 4122 version 3 (MD5 name-based) & variant
    digest[6] = static_cast<uint8_t>((digest[6] & 0x0F) | 0x30);
    digest[8] = static_cast<uint8_t>((digest[8] & 0x3F) | 0x80);

    std::array<char, 40> out{};
    std::snprintf(out.data(), out.size(),
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        digest[0], digest[1], digest[2], digest[3],
        digest[4], digest[5],
        digest[6], digest[7],
        digest[8], digest[9],
        digest[10], digest[11], digest[12], digest[13], digest[14], digest[15]);
    return std::string(out.data());
}

} // namespace mcl::core::crypto
