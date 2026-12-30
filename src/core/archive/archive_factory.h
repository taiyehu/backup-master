#pragma once

#include "archive.h"
#include "core/filesystem/file_system_adapter.h"
#include <string_view>

namespace bm {

struct ArchiveOptions {
    CompressionAlgo compression{};
    CipherAlgo cipher{};
    std::string_view password{};
    uint32_t chunkSize = 1024 * 1024;
};

class ArchiveFactory {
public:
    std::unique_ptr<ArchiveWriter> createWriter(FileHandle file, const ArchiveOptions& options = {},
                                                std::string path = {}) const;
    std::unique_ptr<ArchiveReader> createReader(FileHandle& file, std::string_view password = {},
                                                std::string path = {}, const CancelToken* cancel = nullptr) const;
};

} // namespace bm
