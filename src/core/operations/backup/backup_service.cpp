#include "backup_service.h"
#include "core/filesystem/special_file_handler.h"
#include "core/common/path_validator.h"
#include <filesystem>
#include <atomic>

namespace bm {
namespace {
namespace fs = std::filesystem;

class TemporaryArchive {
public:
    TemporaryArchive(const FileSystemAdapter& adapter, const fs::path& output)
        : disk(adapter) {
        static std::atomic<uint64_t> sequence{};
        auto name = output.filename().wstring();
        // 为进程号和序号预留空间，避免截断 UTF-16 代理对。
        if (name.size() > 216) {
            name.resize(216);
            if (name.back() >= 0xd800 && name.back() <= 0xdbff) name.pop_back();
        }
        auto prefix = L"." + name + L".tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-";
        for (;;) {
            path = (output.parent_path() / (prefix + std::to_wstring(sequence++))).u8string();
            try {
                file = disk.createWrite(path);
                try {
                    id = disk.identity(file.get(), path);
                } catch (...) {
                    file.reset();
                    try { disk.remove(path); } catch (...) {}
                    throw;
                }
                return;
            } catch (const Error& e) {
                if (e.code() != ErrorCode::CONFLICT) throw;
            }
        }
    }

    ~TemporaryArchive() noexcept {
        if (!committed) {
            file.reset();
            try { disk.removeCreated(path, id); } catch (...) {}
        }
    }

    std::string commit(const BackupOptions& options) {
        auto result = disk.commitArchive(path, options.archivePath, options.overwrite);
        committed = true;
        return result;
    }

    const FileSystemAdapter& disk;
    std::string path;
    FileHandle file;
    FileId id;
    bool committed{};
};

} // namespace

BackupResult BackupService::backup(const BackupOptions& input, ProgressReporter& progress,
                                   const CancelToken& cancel) const {
    detail::BackupSlot slot(coordinator);
    progress.reportPhase(Phase::VALIDATE);
    cancel.check();
    BackupOptions options = input;
    options.sourceRoot = disk.absolutePath(input.sourceRoot);
    options.archivePath = disk.absolutePath(input.archivePath);
    auto output = fs::u8path(options.archivePath);
    auto parent = output.parent_path();
    if (disk.fileInfo(options.sourceRoot).type != EntryType::DIRECTORY) {
        throw Error(ErrorCode::INVALID_ARG, "请选择普通源目录", input.sourceRoot);
    }
    auto sourceLock = disk.lockDirectory(options.sourceRoot);
    auto targetLock = disk.lockDirectory(parent.u8string(), FILE_ADD_FILE);
    if (PathValidator::within(disk.finalPath(options.sourceRoot), disk.finalPath(parent.u8string()))) {
        throw Error(ErrorCode::INVALID_ARG, "请将归档保存在源目录之外", input.archivePath);
    }
    if (disk.exists(options.archivePath) && (options.overwrite == OverwritePolicy::FAIL ||
        disk.fileInfo(options.archivePath).type != EntryType::REGULAR)) {
        throw Error(ErrorCode::CONFLICT, "目标归档已存在或类型错误", input.archivePath);
    }
    FilterEngine::validate(options.filter);
    auto scanned = scanner.scan(options.sourceRoot, cancel, progress);
    auto selection = FilterEngine{}.apply(scanned, options.filter, options.sourceRoot, cancel);
    std::vector<ScannedEntry> entries;
    entries.reserve(selection.indices.size());
    for (auto i : selection.indices) entries.push_back(std::move(scanned[i]));
    for (const auto& item : entries) {
        cancel.check();
        if (!SpecialFileHandler::isSupported(item.entry.type)) {
            throw Error(ErrorCode::UNSUPPORTED, "不支持备份此类型", item.diskPath);
        }
    }

    TemporaryArchive temp(disk, output);
    auto writer = archives.createWriter(std::move(temp.file), options.archive, temp.path);
    auto bytes = detail::writeEntries(entries, *writer, progress, cancel);
    writer->finish(cancel);
    cancel.check();
    return {temp.commit(options), entries.size(), bytes, temp.id};
}

} // namespace bm
