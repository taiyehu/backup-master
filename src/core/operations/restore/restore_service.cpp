#include "restore_service.h"
#include "core/filesystem/special_file_handler.h"
#include "core/archive/stream/file_stream.h"
#include <filesystem>
#include "core/common/uuid.h"

namespace bm {
namespace fs = std::filesystem;

class RestoreGuard {
public:
    explicit RestoreGuard(size_t count) {
        created.reserve(count);
        failures.reserve(count);
    }

    ~RestoreGuard() noexcept {
        if (!committed) rollback();
    }

    void trackCreated(std::string path, EntryType type, HANDLE handle = nullptr) {
        created.push_back({std::move(path), {}, {}});
        auto& item = created.back();
        if (type == EntryType::DIRECTORY) {
            item.lock = disk.lockDirectory(item.path);
            handle = item.lock.get();
        }
        if (handle) item.id = disk.identity(handle, item.path);
        else item.id = disk.fileInfo(item.path).id;
    }

    void publish(size_t stageIndex, const std::string& target, const CancelToken& cancel) {
        // 保持解包目录及其祖先的锁。Windows 重命名前必须释放子树目录锁。
        for (size_t i = stageIndex + 1; i < created.size(); ++i) created[i].lock.reset();
        auto& subject = created.at(stageIndex + 1);
        disk.publish(subject.path, *subject.id, target, cancel);
        committed = true;
        auto& stage = created[stageIndex];
        stage.lock.reset();
        disk.removeCreated(stage.path, *stage.id);
    }

    bool published() const noexcept { return committed; }

    RollbackReport rollback() noexcept {
        for (auto it = created.rbegin(); it != created.rend(); ++it) {
            it->lock.reset();
            try {
                if (it->id) disk.removeCreated(it->path, *it->id);
                else record(it->path, "无法确认对象身份，已保留");
            } catch (const Error& e) {
                if (e.code() != ErrorCode::NOT_FOUND) record(it->path, e.what());
            } catch (...) {
                record(it->path, "清理失败");
            }
        }
        committed = true;
        created.clear();
        return std::move(failures);
    }

private:
    void record(std::string& path, const char* reason) noexcept {
        failures.push_back({std::move(path), {}});
        try { failures.back().reason = reason; } catch (...) {}
    }

    struct Created {
        std::string path;
        FileHandle lock;
        std::optional<FileId> id;
    };
    std::vector<Created> created;
    RollbackReport failures;
    FileSystemAdapter disk;
    bool committed{};
};

void RestoreService::writeEntries(FileHandle& file, const RestoreOptions& options, const RestorePlan& plan,
                                  ProgressReporter& progress, const CancelToken& cancel, RestoreGuard& guard) {
    auto reader = archives.createReader(file, options.password, options.archivePath, &cancel);
    std::vector<char> buffer(65536);
    uint64_t done = 0;
    auto applyMetadata = [&](const ArchiveEntry& entry) {
        if (!entry.metadata) return;
        auto path = options.destDir + "/" + entry.path;
        auto reason = MetadataService(disk).restoreMetadata(path, *entry.metadata, options.metadata);
        if (!reason.empty()) warnings.push_back({entry.path, std::move(reason)});
    };
    for (const auto& expected : plan.entries) {
        cancel.check();
        auto e = reader->nextEntry();
        if (!e || e->path != expected.path || e->type != expected.type || e->dataLen != expected.dataLen) {
            throw Error(ErrorCode::FORMAT, "第二遍读取与预检计划不符", expected.path);
        }
        if (e->type != EntryType::REGULAR) continue;
        progress.report(Phase::RESTORE, done, plan.bytes, e->path);
        cancel.check();
        auto path = PathValidator::checkDestinationBoundary(options.destDir, e->path);
        auto output = disk.createWrite(path);
        guard.trackCreated(std::move(path), e->type, output.get());
        FileByteSink sink(output, e->path);
        for (;;) {
            cancel.check();
            size_t n = reader->readEntryData(buffer.data(), buffer.size());
            if (!n) break;
            sink.write(buffer.data(), n);
            done += n;
            progress.report(Phase::RESTORE, done, plan.bytes, e->path);
        }
        sink.flush();
        output.reset();
        applyMetadata(*e);
    }
    reader->finish();
    for (auto type : {EntryType::SYMLINK, EntryType::HARDLINK}) {
        for (auto index : plan.links) {
            cancel.check();
            const auto& link = plan.entries[index];
            if (link.type != type) continue;
            SpecialFileHandler::restore(link, options.destDir, [&](const auto& path) {
                guard.trackCreated(path, type);
            });
            if (type == EntryType::SYMLINK) applyMetadata(link);
        }
    }
    for (auto it = plan.directories.rbegin(); it != plan.directories.rend(); ++it) {
        cancel.check();
        applyMetadata(plan.entries[*it]);
    }
    progress.report(Phase::RESTORE, done, plan.bytes, {}, true);
    cancel.check();
}

RestoreResult RestoreService::restore(const RestoreOptions& input, ProgressReporter& progress,
                                      const CancelToken& cancel) {
    residual.clear();
    warnings.clear();
    progress.reportPhase(Phase::VALIDATE);
    cancel.check();
    RestoreOptions options{disk.absolutePath(input.archivePath), disk.absolutePath(input.destDir),
                           input.metadata, input.password};
    auto file = disk.openRead(options.archivePath);
    auto plan = preparePlan(file, options, progress, cancel);
    cancel.check();
    auto ancestors = lockAncestors(options.destDir, true);
    auto actual = (fs::u8path(options.destDir) / fs::u8path(plan.subject)).u8string();
    if (disk.exists(options.destDir)) {
        PathValidator::checkDestinationBoundary(options.destDir, plan.subject);
    }
    std::vector<std::string> missing;
    auto parent = fs::u8path(options.destDir);
    while (!disk.exists(parent.u8string())) {
        missing.push_back(parent.u8string());
        if (parent == parent.parent_path()) throw Error(ErrorCode::NOT_FOUND, "找不到目标卷", options.destDir);
        parent = parent.parent_path();
    }

    RestoreGuard guard(plan.entries.size() + missing.size() + 1);
    const auto location = options.destDir;
    try {
        progress.report(Phase::RESTORE, 0, plan.bytes, {});
        for (auto it = missing.rbegin(); it != missing.rend(); ++it) {
            cancel.check();
            disk.createDirectory(*it);
            guard.trackCreated(std::move(*it), EntryType::DIRECTORY);
        }
        options.destDir = PathValidator::checkDestinationBoundary(location, ".bkm-restore-" + newUuid());
        disk.createDirectory(options.destDir);
        guard.trackCreated(options.destDir, EntryType::DIRECTORY);
        PathValidator::checkPathConflicts(options.destDir);
        for (auto index : plan.directories) {
            cancel.check();
            auto path = PathValidator::checkDestinationBoundary(options.destDir, plan.entries[index].path);
            disk.createDirectory(path);
            guard.trackCreated(std::move(path), EntryType::DIRECTORY);
        }
        writeEntries(file, options, plan, progress, cancel, guard);
        PathValidator::checkDestinationBoundary(location, plan.subject);
        cancel.check();
        try {
            guard.publish(missing.size(), actual, cancel);
        } catch (const Error& e) {
            if (!guard.published()) throw;
            warnings.push_back({options.destDir, std::string("临时目录清理失败：") + e.what()});
        }
        return {plan.files.size(), plan.directories.size(), plan.links.size(), std::move(warnings), std::move(actual)};
    } catch (...) {
        try { progress.reportPhase(Phase::CLEANUP); } catch (...) {}
        if (!guard.published()) residual = guard.rollback();
        throw;
    }
}

} // namespace bm
