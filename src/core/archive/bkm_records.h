#pragma once

#include "archive.h"
#include <array>

namespace bm::bkm {

// 内存中的字段模型。磁盘布局按偏移逐字段编码，不直接读写结构体。
inline constexpr size_t headerSize = 212;

struct ArchiveHeader {
    std::array<char, 4> magic{'B', 'K', 'M', 'A'};
    uint16_t formatVersion = 3;
    uint16_t flags{};
    uint8_t compressionAlgo{}, cipherAlgo{};
    uint16_t reserved1{};
    uint32_t chunkSize{};
    uint64_t entryCount{}, plaintextSize{}, storedSize{};
    std::array<uint8_t, 16> iv{}, salt{};
    uint32_t kdfIterations{}, reserved2{};
    std::array<uint8_t, 32> payloadHash{};
    uint32_t headerCrc32{};
    std::array<uint8_t, 32> cipherHash{}, passwordTag{}, authTag{};
};

struct EntryHeader {
    EntryType entryType = EntryType::REGULAR;
    uint8_t flags{};
    uint32_t pathLen{};
    uint64_t dataLen{};
    uint32_t metaLen{}, extraLen{}, dataCrc32{}, headerCrc32{};
};

struct MetadataRecord : Metadata {
    uint8_t metaVersion = 1;
    uint16_t ownerSidLen{}, groupSidLen{};
    uint32_t daclLen{};
};

} // namespace bm::bkm
