#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>

namespace mcl::core::crypto {

std::string Sha1Bytes(std::span<const uint8_t> data);
std::string Sha1File(const std::filesystem::path& path, std::stop_token st = {});

std::string Sha256Bytes(std::span<const uint8_t> data);
std::string Sha256File(const std::filesystem::path& path, std::stop_token st = {});

std::string Md5Bytes(std::span<const uint8_t> data);
std::string OfflineUuid(std::string_view playerName);

} // namespace mcl::core::crypto
