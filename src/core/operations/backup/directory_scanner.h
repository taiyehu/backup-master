#pragma once

#include "core/archive/archive.h"
#include "core/filesystem/file_system_adapter.h"
#include "core/task/progress.h"
#include <functional>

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
                                   const std::function<bool(const std::string&)>& isExcluded = {}) const;

private:
    FileSystemAdapter fs;
};

} // namespace bm
