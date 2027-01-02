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
    // 自动任务可在扫描后比较基线，返回 false 时不创建临时归档。
    std::function<bool(const std::vector<ScannedEntry>&)> shouldStore;
    std::function<void(const std::string&)> reportWarnings;
};

struct ArchiveReference {
    std::string archivePath;
    FileId identity{};
};

struct BackupResult : ArchiveReference {
    uint64_t entryCount{}, dataBytes{};
    std::string warnings;
};

class IBackupStorage {
public:
    virtual ~IBackupStorage() = default;
    virtual FileHandle prepare(BackupOptions&, const FileInfo&) const = 0;
    virtual BackupResult save(const BackupOptions&, const std::vector<ScannedEntry>&,
                              ProgressReporter&, const CancelToken&) const = 0;
};

class ArchiveStorage final : public IBackupStorage {
public:
    explicit ArchiveStorage(const ArchiveFactory& factory) : archives(factory) {}
    FileHandle prepare(BackupOptions&, const FileInfo&) const override;
    BackupResult save(const BackupOptions&, const std::vector<ScannedEntry>&,
                      ProgressReporter&, const CancelToken&) const override;
private:
    const ArchiveFactory& archives;
    FileSystemAdapter disk;
};

class BackupService {
public:
    BackupService(TaskCoordinator& tasks, const ArchiveFactory& factory)
        : BackupService(tasks, std::make_shared<ArchiveStorage>(factory)) {}
    BackupService(TaskCoordinator& tasks, std::shared_ptr<const IBackupStorage> target)
        : coordinator(tasks), storage(std::move(target)) {
        if (!storage) throw Error(ErrorCode::INVALID_ARG, "缺少备份存储");
    }
    BackupResult backup(const BackupOptions& options, ProgressReporter& progress,
                        const CancelToken& cancel) const;

private:
    TaskCoordinator& coordinator;
    std::shared_ptr<const IBackupStorage> storage;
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
