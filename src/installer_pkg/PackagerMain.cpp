#include "installer_pkg/ArchiveFormat.h"
#include "core/Encoding.h"

#include <windows.h>
#include <compressapi.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

void AppendBytes(std::vector<uint8_t>& buf, const void* data, size_t size) {
    if (size == 0) return;
    const auto* ptr = static_cast<const uint8_t*>(data);
    buf.insert(buf.end(), ptr, ptr + size);
}

template <typename T>
void AppendPod(std::vector<uint8_t>& buf, const T& value) {
    AppendBytes(buf, &value, sizeof(T));
}

bool ReadFileAll(const fs::path& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return false;
    const std::streamoff sz = in.tellg();
    if (sz < 0) return false;
    out.resize(static_cast<size_t>(sz));
    in.seekg(0);
    if (sz > 0) {
        in.read(reinterpret_cast<char*>(out.data()), sz);
    }
    return static_cast<bool>(in);
}

struct PackEntry {
    std::string relPathUtf8;
    fs::path absPath;
};

} // namespace

int wmain(int argc, wchar_t* argv[]) {
    if (argc != 5) {
        std::cerr << "Usage: ApexPackager <stubExe> <appExe> <assetsDir> <outSetupExe>\n";
        return 1;
    }

    const fs::path stubExe = argv[1];
    const fs::path appExe = argv[2];
    const fs::path assetsDir = argv[3];
    const fs::path outSetupExe = argv[4];

    std::error_code ec;
    if (!fs::is_regular_file(stubExe, ec) || !fs::is_regular_file(appExe, ec) || !fs::is_directory(assetsDir, ec)) {
        std::cerr << "[ERROR] One or more input paths do not exist.\n";
        return 1;
    }

    std::vector<PackEntry> entries;
    entries.push_back({"ApexNativeMC.exe", appExe});

    for (const auto& e : fs::recursive_directory_iterator(assetsDir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const fs::path rel = fs::relative(e.path(), assetsDir, ec);
        if (ec) continue;
        std::string relUtf8 = "assets/" + mcl::core::PathToUtf8(rel);
        std::replace(relUtf8.begin(), relUtf8.end(), '\\', '/');
        entries.push_back({std::move(relUtf8), e.path()});
    }

    std::sort(entries.begin() + 1, entries.end(), [](const PackEntry& a, const PackEntry& b) {
        return a.relPathUtf8 < b.relPathUtf8;
    });

    std::vector<uint8_t> rawArchive;
    AppendBytes(rawArchive, mcl::pkg::kArchiveMagic, sizeof(mcl::pkg::kArchiveMagic));
    const uint32_t fileCount = static_cast<uint32_t>(entries.size());
    AppendPod(rawArchive, fileCount);

    for (const auto& entry : entries) {
        std::vector<uint8_t> data;
        if (!ReadFileAll(entry.absPath, data)) {
            std::cerr << "[ERROR] Failed to read: " << entry.relPathUtf8 << "\n";
            return 1;
        }
        const uint32_t pathLen = static_cast<uint32_t>(entry.relPathUtf8.size());
        const uint64_t dataLen = static_cast<uint64_t>(data.size());
        AppendPod(rawArchive, pathLen);
        AppendBytes(rawArchive, entry.relPathUtf8.data(), pathLen);
        AppendPod(rawArchive, dataLen);
        AppendBytes(rawArchive, data.data(), data.size());
    }

    COMPRESSOR_HANDLE comp = nullptr;
    if (!CreateCompressor(COMPRESS_ALGORITHM_MSZIP, nullptr, &comp) || !comp) {
        std::cerr << "[ERROR] CreateCompressor failed (" << GetLastError() << ")\n";
        return 1;
    }

    SIZE_T compressedCap = 0;
    Compress(comp, rawArchive.data(), rawArchive.size(), nullptr, 0, &compressedCap);
    if (compressedCap == 0) {
        CloseCompressor(comp);
        std::cerr << "[ERROR] Compress size query failed (" << GetLastError() << ")\n";
        return 1;
    }

    std::vector<uint8_t> compressed(compressedCap);
    SIZE_T compressedSize = 0;
    if (!Compress(comp, rawArchive.data(), rawArchive.size(),
                  compressed.data(), compressed.size(), &compressedSize)) {
        const DWORD err = GetLastError();
        CloseCompressor(comp);
        std::cerr << "[ERROR] Compress failed (" << err << ")\n";
        return 1;
    }
    CloseCompressor(comp);
    compressed.resize(compressedSize);

    std::vector<uint8_t> stubBytes;
    if (!ReadFileAll(stubExe, stubBytes) || stubBytes.empty()) {
        std::cerr << "[ERROR] Failed to read stub executable.\n";
        return 1;
    }

    if (outSetupExe.has_parent_path()) {
        fs::create_directories(outSetupExe.parent_path(), ec);
    }

    std::ofstream out(outSetupExe, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        std::cerr << "[ERROR] Failed to create output setup executable.\n";
        return 1;
    }

    out.write(reinterpret_cast<const char*>(stubBytes.data()), static_cast<std::streamsize>(stubBytes.size()));
    out.write(reinterpret_cast<const char*>(compressed.data()), static_cast<std::streamsize>(compressed.size()));

    mcl::pkg::PayloadFooter footer{};
    std::memcpy(footer.magic, mcl::pkg::kFooterMagic, sizeof(footer.magic));
    footer.payloadOffset = static_cast<uint64_t>(stubBytes.size());
    footer.compressedSize = static_cast<uint64_t>(compressed.size());
    footer.rawSize = static_cast<uint64_t>(rawArchive.size());
    out.write(reinterpret_cast<const char*>(&footer), sizeof(footer));
    out.flush();

    if (!out) {
        std::cerr << "[ERROR] Failed while writing output setup executable.\n";
        return 1;
    }

    const double ratio = rawArchive.empty()
        ? 100.0
        : (100.0 * static_cast<double>(compressed.size()) / static_cast<double>(rawArchive.size()));
    std::cout << "[ApexPackager] Packed " << entries.size() << " files ("
              << rawArchive.size() << " -> " << compressed.size() << " bytes, "
              << static_cast<int>(ratio + 0.5) << "%) into "
              << mcl::core::PathToUtf8(outSetupExe) << "\n";
    return 0;
}
