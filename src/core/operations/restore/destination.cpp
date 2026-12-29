#include "destination.h"
#include <filesystem>

namespace bm {
namespace fs = std::filesystem;

std::vector<FileHandle> lockAncestors(const std::string& path, bool allowMissing) {
    FileSystemAdapter disk;
    std::vector<FileHandle> handles;
    auto full = fs::u8path(disk.absolutePath(path));
    auto current = full.root_path();
    auto relative = full.relative_path();
    for (const auto& part : relative) {
        current /= part;
        auto name = current.u8string();
        if (allowMissing && !disk.exists(name)) break;
        handles.push_back(disk.lockDirectory(name));
    }
    return handles;
}

bool PathValidator::within(std::wstring_view root, std::wstring_view path) {
    return path.size() >= root.size() &&
        CompareStringOrdinal(root.data(), int(root.size()), path.data(), int(root.size()), TRUE) == CSTR_EQUAL &&
        (path.size() == root.size() || path[root.size()] == L'\\');
}

void PathValidator::checkPathConflicts(const std::string& root) {
    FileSystemAdapter disk;
    auto locks = lockAncestors(root, true);
    if (disk.exists(root)) {
        if (!disk.enumerate(root).empty()) {
            throw Error(ErrorCode::CONFLICT, "请指定空目录或新目录", root);
        }
        disk.lockDirectory(root, FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY);
    } else {
        auto parent = fs::u8path(disk.absolutePath(root)).parent_path();
        while (!disk.exists(parent.u8string())) {
            if (parent == parent.parent_path()) throw Error(ErrorCode::NOT_FOUND, "目标卷不存在", root);
            parent = parent.parent_path();
        }
        disk.lockDirectory(parent.u8string(), FILE_ADD_SUBDIRECTORY);
    }
}

std::string PathValidator::checkDestinationBoundary(const std::string& root, const std::string& path) {
    validateRelativePath(path);
    FileSystemAdapter disk;
    auto full = fs::u8path(root) / fs::u8path(path);
    auto parent = full.parent_path().u8string();
    auto locks = lockAncestors(parent);
    if (!within(disk.finalPath(root), disk.finalPath(parent))) {
        throw Error(ErrorCode::FORMAT, "还原路径越界", path);
    }
    if (disk.exists(full.u8string())) throw Error(ErrorCode::CONFLICT, "还原目标冲突", path);
    return full.u8string();
}

} // namespace bm
