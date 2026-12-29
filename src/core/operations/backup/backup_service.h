#pragma once

#include "filter_engine.h"
#include "core/archive/archive_factory.h"
#include "core/task/task_coordinator.h"

namespace bm {

struct BackupOptions {
    std::string sourceRoot, archivePath;
    OverwritePolicy overwrite = OverwritePolicy::UNIQUE;
    FilterCriteria filter{};
    ArchiveOptions archive{};
};

struct BackupResult {
    std::string archivePath;
    uint64_t entryCount{}, dataBytes{};
    FileId identity{};
};

class BackupService {
public:
    BackupService(TaskCoordinator& tasks, const ArchiveFactory& factory)
        : coordinator(tasks), archives(factory) {}
    BackupResult backup(const BackupOptions& options, ProgressReporter& progress,
                        const CancelToken& cancel) const;

private:
    TaskCoordinator& coordinator;
    const ArchiveFactory& archives;
    FileSystemAdapter disk;
    DirectoryScanner scanner;
};

namespace detail {

class BackupSlot {
public:
    explicit BackupSlot(TaskCoordinator& tasks) : coordinator(tasks) {
        if (!coordinator.tryStartBackup()) throw Error(ErrorCode::BUSY, "已有备份任务正在执行");
    }
    BackupSlot(const BackupSlot&) = delete;
    BackupSlot& operator=(const BackupSlot&) = delete;
    ~BackupSlot() noexcept { coordinator.finishBackup(); }
private:
    TaskCoordinator& coordinator;
};

uint64_t writeEntries(const std::vector<ScannedEntry>& entries, ArchiveWriter& writer,
                      ProgressReporter& progress, const CancelToken& cancel);

} // namespace detail
} // namespace bm
