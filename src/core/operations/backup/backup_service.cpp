#include "backup_service.h"
#include "core/filesystem/special_file_handler.h"
#include "core/common/path_validator.h"
#include "core/filesystem/metadata_service.h"
#include <filesystem>
#include <atomic>
#include <map>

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
    auto info = disk.fileInfo(options.sourceRoot);
    bool directory = info.type == EntryType::DIRECTORY;
    auto source = fs::u8path(options.sourceRoot);
    auto name = source.filename().u8string();
    bool shareRoot = source.root_name().wstring().size() > 2 && source.relative_path() == source.filename();
    if (name.empty() || shareRoot || (!directory && info.type != EntryType::REGULAR)) {
        throw Error(ErrorCode::INVALID_ARG, "请选择普通文件或非卷根目录", input.sourceRoot);
    }
    PathValidator::validateRelativePath(name);
    if (!directory && !options.filter.empty()) {
        throw Error(ErrorCode::INVALID_ARG, "单文件备份不能使用筛选条件", input.sourceRoot);
    }
    auto sourceLock = directory ? disk.lockDirectory(options.sourceRoot) : disk.openRead(options.sourceRoot);
    if (disk.identity(sourceLock.get(), options.sourceRoot) != info.id) {
        throw Error(ErrorCode::CONFLICT, "备份源已变更", input.sourceRoot);
    }
    auto targetLock = storage->prepare(options, info);
    FilterEngine::validate(options.filter);
    ArchiveEntry subject;
    subject.path = name;
    subject.type = info.type;
    subject.metadata = MetadataService(disk).readMetadata(options.sourceRoot);
    if (!directory) subject.dataLen = info.size;
    std::vector<ScannedEntry> entries;
    entries.push_back({options.sourceRoot, std::move(subject)});
    if (directory) {
        auto scanned = scanner.scan(options.sourceRoot, cancel, progress, [&](const auto& path) {
            return FilterEngine::isExplicitlyExcluded(path, options.filter);
        });
        if (!scanned.empty() || !options.filter.empty()) {
            auto selection = FilterEngine{}.apply(scanned, options.filter, options.sourceRoot, cancel);
            entries.reserve(1 + selection.indices.size());
            std::map<FileId, std::string> originals;
            for (auto i : selection.indices) {
                auto& entry = scanned[i].entry;
                entry.path = name + "/" + entry.path;
                if (entry.type == EntryType::REGULAR && scanned[i].linkCount > 1) {
                    auto [first, inserted] = originals.try_emplace(scanned[i].id, entry.path);
                    if (!inserted) {
                        entry.type = EntryType::HARDLINK;
                        entry.metadata.reset();
                        entry.linkTarget = first->second;
                        entry.dataLen = entry.linkTarget->size();
                    }
                }
                entries.push_back(std::move(scanned[i]));
            }
        }
    } else {
        progress.report(Phase::SCAN, 0, 0, name, true);
    }
    std::string warnings;
    for (const auto& item : entries) {
        cancel.check();
        if (item.entry.metadata) {
            auto reason = MetadataService(disk).backupWarning(item.diskPath, item.entry.metadata->attributes);
            if (!reason.empty()) warnings += item.entry.path + "：" + reason + "\n";
        }
        if (!SpecialFileHandler::isSupported(item.entry.type)) {
            throw Error(ErrorCode::UNSUPPORTED, "不支持备份此类型", item.diskPath);
        }
    }

    if (options.shouldStore && !options.shouldStore(entries)) return {};
    if (!warnings.empty() && options.reportWarnings) options.reportWarnings(warnings);
    auto result = storage->save(options, entries, progress, cancel);
    result.warnings = std::move(warnings);
    return result;
}

FileHandle ArchiveStorage::prepare(BackupOptions& options, const FileInfo& info) const {
    options.archivePath = disk.absolutePath(options.archivePath);
    auto output = fs::u8path(options.archivePath);
    auto parent = output.parent_path();
    auto targetLock = disk.lockDirectory(parent.u8string(), FILE_ADD_FILE);
    if (info.type == EntryType::DIRECTORY && PathValidator::within(disk.finalPath(options.sourceRoot), disk.finalPath(parent.u8string()))) {
        throw Error(ErrorCode::INVALID_ARG, "请将归档保存在源目录之外", options.archivePath);
    }
    if (disk.exists(options.archivePath)) {
        auto target = disk.fileInfo(options.archivePath);
        if (target.id == info.id || options.overwrite == OverwritePolicy::FAIL ||
            target.type != EntryType::REGULAR) {
            throw Error(ErrorCode::CONFLICT, "目标归档与源相同、已存在或类型错误", options.archivePath);
        }
    }
    return targetLock;
}

BackupResult ArchiveStorage::save(const BackupOptions& options, const std::vector<ScannedEntry>& entries,
                                  ProgressReporter& progress, const CancelToken& cancel) const {
    TemporaryArchive temp(disk, fs::u8path(options.archivePath));
    auto writer = archives.createWriter(std::move(temp.file), options.archive, temp.path);
    auto bytes = detail::writeEntries(entries, *writer, progress, cancel);
    writer->finish(cancel);
    cancel.check();
    return {{temp.commit(options), temp.id}, entries.size(), bytes};
}

} // namespace bm
