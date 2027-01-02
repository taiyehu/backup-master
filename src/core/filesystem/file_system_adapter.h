#pragma once

#include "core/common/entry_type.h"
#include <windows.h>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bm {

class CancelToken;

struct CloseFile {
    void operator()(HANDLE handle) const noexcept { CloseHandle(handle); }
};

using FileHandle = std::unique_ptr<void, CloseFile>;
using FileId = std::pair<uint32_t, uint64_t>;

struct FileInfo {
    EntryType type{};
    FileId id{};
    uint64_t size{};
    bool directoryLink{};
    bool junction{};
    std::string linkTarget;
};

enum class OverwritePolicy { UNIQUE, REPLACE, FAIL };

class FileSystemAdapter {
public:
    using Path = std::string;
    std::vector<Path> enumerate(const Path& dir, const std::function<void()>& check = {}) const;
    FileInfo fileInfo(const Path& path) const;
    bool exists(const Path& path) const;
    static std::wstring nativeName(const Path& path);
    Path absolutePath(const Path& path) const;
    std::wstring finalPath(const Path& path) const;
    FileHandle lockDirectory(const Path& path, DWORD access = FILE_READ_ATTRIBUTES) const;
    FileHandle openAttributes(const Path& path, DWORD access) const;
    FileHandle openRead(const Path& path) const;
    FileHandle createWrite(const Path& path) const;
    void createDirectory(const Path& path) const;
    void remove(const Path& path) const;
    FileId identity(HANDLE handle, const Path& path) const;
    void removeCreated(const Path& path, FileId expected) const;
    void publish(const Path& path, FileId expected, const Path& target, const CancelToken& cancel) const;
    void removeArchive(const Path& path, FileId expected) const;
    Path commitArchive(const Path& temp, const Path& target, OverwritePolicy policy) const;
};

[[noreturn]] void fileError(const std::string& path, const char* operation, DWORD code);
void decodeLink(const unsigned char* data, size_t bytes, const std::string& path, FileInfo& info);

} // namespace bm
