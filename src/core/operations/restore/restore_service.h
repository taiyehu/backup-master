#pragma once

#include "destination.h"
#include "core/filesystem/metadata_service.h"
#include "core/archive/archive_factory.h"
#include "core/task/progress.h"

namespace bm {

struct RestoreOptions {
    std::string archivePath, destDir;
    MetadataMode metadata = MetadataMode::BEST_EFFORT;
    std::string_view password{};
};

struct RestorePlan {
    std::vector<ArchiveEntry> entries;
    std::vector<size_t> directories, files, links;
    uint64_t bytes{};
};

class RestorePlanner {
public:
    explicit RestorePlanner(std::string dest) : root(std::move(dest)) {}
    RestorePlan buildPlan(std::vector<ArchiveEntry> entries) const;
private:
    void validateDependencies(const std::vector<ArchiveEntry>& entries) const;
    static void detectCycles(const std::vector<size_t>& next);
    static RestorePlan orderEntries(std::vector<ArchiveEntry> entries);
    std::string root;
};

struct ResidualItem {
    std::string path, reason;
};
using RollbackReport = std::vector<ResidualItem>;

struct RestoreResult {
    uint64_t files{}, directories{}, links{};
    std::vector<ResidualItem> warnings;
};

class RestoreService {
public:
    explicit RestoreService(const ArchiveFactory& factory) : archives(factory) {}
    RestoreResult restore(const RestoreOptions& options, ProgressReporter& progress,
                          const CancelToken& cancel);
    const RollbackReport& rollbackReport() const noexcept { return residual; }
private:
    RestorePlan preparePlan(FileHandle& file, const RestoreOptions& options,
                            ProgressReporter& progress, const CancelToken& cancel) const;
    void writeEntries(FileHandle& file, const RestoreOptions& options, const RestorePlan& plan,
                      ProgressReporter& progress, const CancelToken& cancel, class RestoreGuard& guard);
    const ArchiveFactory& archives;
    RollbackReport residual;
    std::vector<ResidualItem> warnings;
    FileSystemAdapter disk;
};

} // namespace bm
