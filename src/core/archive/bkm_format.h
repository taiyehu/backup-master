#pragma once

#include "bkm_records.h"
#include <string_view>

namespace bm::bkm {

struct BkmFormat {
    static void validateSubject(const ArchiveEntry& entry, bool first);
    static std::string writeHeader(const ArchiveHeader& header);
    static ArchiveHeader parseHeader(std::string_view bytes, uint64_t fileSize);
    static void validateHeader(const ArchiveHeader& header);
    static std::string writeMetadata(const Metadata& metadata);
    static MetadataRecord parseMetadata(std::string_view bytes);
    static std::string writeEntryHeader(const ArchiveEntry& entry, uint32_t dataCrc);
    static EntryHeader parseEntryHeader(std::string_view fixed);
    static ArchiveEntry parseEntry(std::string_view bytes, const EntryHeader& header);
};

} // namespace bm
