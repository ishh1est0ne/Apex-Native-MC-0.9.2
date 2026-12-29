#pragma once

#include <cstdint>

namespace mcl::pkg {

inline constexpr char kArchiveMagic[8] = {'A', 'P', 'E', 'X', 'P', 'K', 'G', '1'};
inline constexpr char kFooterMagic[8]  = {'A', 'P', 'E', 'X', 'E', 'N', 'D', '1'};

#pragma pack(push, 1)
struct PayloadFooter {
    char magic[8];
    uint64_t payloadOffset;
    uint64_t compressedSize;
    uint64_t rawSize;
};
#pragma pack(pop)

static_assert(sizeof(PayloadFooter) == 32, "PayloadFooter must be exactly 32 bytes");

} // namespace mcl::pkg
