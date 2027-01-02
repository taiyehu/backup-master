#pragma once

#include "file_system_adapter.h"
#include "core/archive/archive.h"

namespace bm {

enum class MetadataMode { BEST_EFFORT, NONE, REQUIRE_ALL };

class MetadataService {
public:
    explicit MetadataService(const FileSystemAdapter& adapter) : disk(adapter) {}
    std::string backupWarning(const std::string& path, DWORD attributes) const;
    Metadata readMetadata(const std::string& path) const;
    std::string restoreMetadata(const std::string& path, const Metadata& record, MetadataMode mode) const;
private:
    const FileSystemAdapter& disk;
};

} // namespace bm
