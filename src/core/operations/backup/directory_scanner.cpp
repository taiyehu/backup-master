#include "directory_scanner.h"
#include "core/filesystem/metadata_service.h"
#include <map>

namespace bm {

std::vector<ScannedEntry> DirectoryScanner::scan(const std::string& sourceRoot,
                                                 const CancelToken& cancel,
                                                 ProgressReporter& progress) const {
    cancel.check();
    progress.report(Phase::SCAN, 0, 0, {});
    cancel.check();
    if (fs.fileInfo(sourceRoot).type != EntryType::DIRECTORY) {
        throw Error(ErrorCode::INVALID_ARG, "备份源必须是普通目录", sourceRoot);
    }

    std::vector<ScannedEntry> result;
    std::map<FileId, std::string> originals;
    std::vector<std::string> pending;
    const auto prefix = sourceRoot + (sourceRoot.find_last_of("/\\") == sourceRoot.size() - 1
                                      ? "" : "/");
    // 同层倒序入栈，避免深目录递归耗尽调用栈。
    auto enqueue = [&](const std::string& directory, const std::string& relative) {
        cancel.check();
        auto names = fs.enumerate(directory, [&] { cancel.check(); });
        for (auto it = names.rbegin(); it != names.rend(); ++it) {
            pending.push_back(relative.empty() ? *it : relative + "/" + *it);
        }
    };
    enqueue(sourceRoot, {});
    while (!pending.empty()) {
        cancel.check();
        ArchiveEntry entry;
        entry.path = std::move(pending.back());
        pending.pop_back();
        auto diskPath = prefix + entry.path;
        progress.report(Phase::SCAN, 0, 0, entry.path);
        cancel.check();
        auto info = fs.fileInfo(diskPath);
        entry.type = info.type;
        switch (info.type) {
        case EntryType::DIRECTORY:
            enqueue(diskPath, entry.path);
            break;
        case EntryType::REGULAR: {
            // 仅验证可读性。内容由归档写入阶段使用稳定句柄读取。
            fs.openRead(diskPath);
            auto [first, inserted] = originals.try_emplace(info.id, entry.path);
            if (inserted) {
                entry.dataLen = info.size;
            } else {
                entry.type = EntryType::HARDLINK;
                entry.linkTarget = first->second;
            }
            break;
        }
        case EntryType::SYMLINK:
            entry.linkTarget = std::move(info.linkTarget);
            entry.directoryLink = info.directoryLink;
            entry.junction = info.junction;
            break;
        default:
            throw Error(ErrorCode::UNSUPPORTED, "不支持的源文件类型", diskPath);
        }
        if (entry.linkTarget) {
            entry.dataLen = entry.linkTarget->size();
        }
        if (entry.type != EntryType::HARDLINK) {
            entry.metadata = MetadataService(fs).readMetadata(diskPath);
        }
        result.push_back({std::move(diskPath), std::move(entry)});
    }
    cancel.check();
    progress.report(Phase::SCAN, 0, 0, {}, true);
    cancel.check();
    return result;
}

} // namespace bm
