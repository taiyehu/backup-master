#pragma once

#include "core/archive/archive.h"
#include "core/filesystem/file_system_adapter.h"
#include "core/task/progress.h"

namespace bm {

struct ScannedEntry {
    std::string diskPath;
    ArchiveEntry entry;
    FileId id{};
    DWORD linkCount{};
};

class DirectoryScanner {
public:
    std::vector<ScannedEntry> scan(const std::string& sourceRoot, const CancelToken& cancel,
                                   ProgressReporter& progress,
                                   const std::vector<std::string>& excludedPaths = {}) const;

private:
    FileSystemAdapter fs;
};

} // namespace bm
