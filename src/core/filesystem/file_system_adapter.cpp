#include "file_system_adapter.h"
#include "core/common/error.h"
#include "core/task/progress.h"
#include <winioctl.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>

namespace bm {

[[noreturn]] void fileError(const std::string& path, const char* operation, DWORD code) {
    ErrorCode category = ErrorCode::IO;
    switch (code) {
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL:
        throw Error(ErrorCode::IO, "磁盘空间不足", path);
    case ERROR_ACCESS_DENIED:
        throw Error(ErrorCode::IO, std::string(operation) + "失败，请检查访问权限", path);
    case ERROR_PATH_NOT_FOUND:
    case ERROR_FILE_NOT_FOUND:
        category = ErrorCode::NOT_FOUND;
        break;
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
        category = ErrorCode::CONFLICT;
        break;
    }
    throw Error(category, operation + std::string("失败（Windows 错误 ") +
                std::to_string(code) + "）", path);
}

namespace {

using Path = std::string;

std::wstring nativePath(const Path& path) {
    if (path.empty() || path.find('\0') != Path::npos || path.size() > 4 * 32767) {
        throw Error(ErrorCode::INVALID_ARG, "路径无效", path);
    }
    std::wstring wide(path.size(), L'\0');
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(),
        static_cast<int>(path.size()), wide.data(), static_cast<int>(wide.size()));
    if (!length) {
        throw Error(ErrorCode::INVALID_ARG, "路径编码无效");
    }
    wide.resize(length);
    std::replace(wide.begin(), wide.end(), L'/', L'\\');
    if (wide.rfind(L"\\\\?\\", 0) == 0) {
        return wide;
    }
    std::wstring full(32768, L'\0');
    DWORD count = GetFullPathNameW(wide.c_str(), static_cast<DWORD>(full.size()),
                                   full.data(), nullptr);
    if (!count || count >= full.size()) {
        fileError(path, "转换路径", count ? ERROR_FILENAME_EXCED_RANGE : GetLastError());
    }
    full.resize(count);
    return full.rfind(L"\\\\", 0) == 0 ? L"\\\\?\\UNC\\" + full.substr(2) : L"\\\\?\\" + full;
}

Path utf8(std::wstring_view value, const Path& path) {
    Path result(value.size() * 3, '\0');
    int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), result.data(), static_cast<int>(result.size()),
        nullptr, nullptr);
    if (!length) {
        fileError(path, "转换文件名", GetLastError());
    }
    result.resize(length);
    return result;
}

FileHandle openFile(const Path& path, DWORD access, DWORD sharing, DWORD creation) {
    const auto name = nativePath(path);
    HANDLE raw = CreateFileW(name.c_str(), access, sharing, nullptr, creation,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (raw == INVALID_HANDLE_VALUE) {
        fileError(path, "打开文件", GetLastError());
    }
    return FileHandle(raw);
}

BY_HANDLE_FILE_INFORMATION describe(HANDLE handle, const Path& path) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info)) {
        fileError(path, "读取文件信息", GetLastError());
    }
    return info;
}

void readLink(HANDLE handle, const Path& path, FileInfo& info) {
    std::array<unsigned char, MAXIMUM_REPARSE_DATA_BUFFER_SIZE> data{};
    DWORD bytes{};
    if (!DeviceIoControl(handle, FSCTL_GET_REPARSE_POINT, nullptr, 0, data.data(),
                         static_cast<DWORD>(data.size()), &bytes, nullptr)) {
        fileError(path, "读取链接", GetLastError());
    }
    decodeLink(data.data(), bytes, path, info);
}

struct CloseSearch {
    void operator()(HANDLE handle) const noexcept { FindClose(handle); }
};

} // namespace

void decodeLink(const unsigned char* data, size_t bytes, const Path& path, FileInfo& info) {
    // 两类重解析记录共用 8 字节头及两组偏移和长度，符号链接另有 4 字节标志。
    if (!data || bytes < 16) {
        throw Error(ErrorCode::IO, "链接记录不完整", path);
    }
    DWORD tag{};
    std::memcpy(&tag, data, sizeof(tag));
    info.type = EntryType::SYMLINK;
    info.junction = tag == IO_REPARSE_TAG_MOUNT_POINT;
    if (!info.junction && tag != IO_REPARSE_TAG_SYMLINK) {
        throw Error(ErrorCode::UNSUPPORTED, "不支持的重解析点", path);
    }
    const size_t base = info.junction ? 16 : 20;
    WORD fields[4]{};
    std::memcpy(fields, data + 8, sizeof(fields));
    const size_t offset = base + (fields[3] ? fields[2] : fields[0]);
    const size_t length = fields[3] ? fields[3] : fields[1];
    if (!length || (offset | length) % 2 || offset + length > bytes) {
        throw Error(ErrorCode::IO, "链接目标无效", path);
    }
    std::wstring target(length / sizeof(wchar_t), L'\0');
    std::memcpy(target.data(), data + offset, length);
    info.linkTarget = utf8(target, path);
}

FileInfo FileSystemAdapter::fileInfo(const Path& path) const {
    auto handle = openFile(path, FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING);
    const auto raw = describe(handle.get(), path);
    FileInfo info;
    info.id = {raw.dwVolumeSerialNumber, (uint64_t(raw.nFileIndexHigh) << 32) | raw.nFileIndexLow};
    const bool directory = (raw.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (raw.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        info.directoryLink = directory;
        readLink(handle.get(), path, info);
    } else if (directory) {
        info.type = EntryType::DIRECTORY;
    } else {
        info.type = EntryType::REGULAR;
        info.size = (uint64_t(raw.nFileSizeHigh) << 32) | raw.nFileSizeLow;
    }
    return info;
}

std::vector<Path> FileSystemAdapter::enumerate(const Path& dir,
                                              const std::function<void()>& check) const {
    auto guard = openFile(dir, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
    const auto attrs = describe(guard.get(), dir).dwFileAttributes;
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
        throw Error(ErrorCode::INVALID_ARG, "需要普通目录", dir);
    }
    auto pattern = nativePath(dir);
    pattern += pattern.back() == L'\\' ? L"*" : L"\\*";
    WIN32_FIND_DATAW item{};
    HANDLE raw = FindFirstFileW(pattern.c_str(), &item);
    if (raw == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND) {
            return {};
        }
        fileError(dir, "枚举目录", code);
    }
    std::unique_ptr<void, CloseSearch> search(raw);
    std::vector<std::wstring> names;
    do {
        if (check) {
            check();
        }
        std::wstring_view name = item.cFileName;
        if (name != L"." && name != L"..") {
            names.emplace_back(name);
        }
    } while (FindNextFileW(search.get(), &item));
    const DWORD code = GetLastError();
    if (code != ERROR_NO_MORE_FILES) {
        fileError(dir, "枚举目录", code);
    }
    std::sort(names.begin(), names.end(), [](const auto& a, const auto& b) {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, FALSE) == CSTR_LESS_THAN;
    });
    std::vector<Path> result;
    result.reserve(names.size());
    for (const auto& name : names) {
        result.push_back(utf8(name, dir));
    }
    return result;
}

std::wstring FileSystemAdapter::nativeName(const Path& path) {
    return nativePath(path);
}

bool FileSystemAdapter::exists(const Path& path) const {
    auto name = nativePath(path);
    if (GetFileAttributesW(name.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    auto code = GetLastError();
    if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return false;
    fileError(path, "检查路径", code);
}

Path FileSystemAdapter::absolutePath(const Path& path) const {
    auto name = nativePath(path);
    if (name.rfind(L"\\\\?\\UNC\\", 0) == 0) {
        name = L"\\\\" + name.substr(8);
    } else {
        name.erase(0, 4);
    }
    while (name.size() > 3 && name.back() == L'\\') name.pop_back();
    if (name.find(L':', 2) != name.npos || name.find(L"\\..\\") != name.npos ||
        name.find(L"\\.\\") != name.npos) {
        throw Error(ErrorCode::INVALID_ARG, "路径无效", path);
    }
    return utf8(name, path);
}

std::wstring FileSystemAdapter::finalPath(const Path& path) const {
    auto file = openFile(path, FILE_READ_ATTRIBUTES,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING);
    std::wstring result(32768, 0);
    DWORD n = GetFinalPathNameByHandleW(file.get(), result.data(), DWORD(result.size()), 0);
    if (!n || n >= result.size()) fileError(path, "解析最终路径", n ? ERROR_BUFFER_OVERFLOW : GetLastError());
    result.resize(n);
    if (result.back() == L'\\') result.pop_back();
    return result;
}

FileHandle FileSystemAdapter::lockDirectory(const Path& path, DWORD access) const {
    auto handle = openFile(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING);
    auto attrs = describe(handle.get(), path).dwFileAttributes;
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
        throw Error(ErrorCode::CONFLICT, "路径必须为普通目录且不能经过重解析点", path);
    }
    return handle;
}

FileHandle FileSystemAdapter::openAttributes(const Path& path, DWORD access) const {
    return openFile(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING);
}

FileHandle FileSystemAdapter::openRead(const Path& path) const {
    auto handle = openFile(path, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING);
    if (describe(handle.get(), path).dwFileAttributes &
        (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) {
        throw Error(ErrorCode::INVALID_ARG, "需要普通文件", path);
    }
    return handle;
}

FileHandle FileSystemAdapter::createWrite(const Path& path) const {
    return openFile(path, GENERIC_WRITE, 0, CREATE_NEW);
}

void FileSystemAdapter::createDirectory(const Path& path) const {
    auto name = nativePath(path);
    if (!CreateDirectoryW(name.c_str(), nullptr)) {
        fileError(path, "创建目录", GetLastError());
    }
}

FileId FileSystemAdapter::identity(HANDLE handle, const Path& path) const {
    auto raw = describe(handle, path);
    return {raw.dwVolumeSerialNumber, (uint64_t(raw.nFileIndexHigh) << 32) | raw.nFileIndexLow};
}

void FileSystemAdapter::removeArchive(const Path& path, FileId expected) const {
    auto handle = openFile(path, DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ, OPEN_EXISTING);
    auto info = describe(handle.get(), path);
    if (identity(handle.get(), path) != expected || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
        throw Error(ErrorCode::CONFLICT, "归档身份或类型已变化", path);
    }
    FILE_DISPOSITION_INFO disposition{TRUE};
    if (!SetFileInformationByHandle(handle.get(), FileDispositionInfo, &disposition, sizeof(disposition))) {
        fileError(path, "淘汰归档", GetLastError());
    }
}

void FileSystemAdapter::removeCreated(const Path& path, FileId expected) const {
    // 检查与删除使用同一句柄。即使原路径已被其他程序占用也不能删除替代文件。
    auto handle = openFile(path, DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           OPEN_EXISTING);
    if (identity(handle.get(), path) != expected) {
        throw Error(ErrorCode::CONFLICT, "路径已被其他对象替换，已保留", path);
    }
    if (describe(handle.get(), path).dwFileAttributes & FILE_ATTRIBUTE_READONLY) {
        auto attr = openAttributes(path, FILE_WRITE_ATTRIBUTES);
        FILE_BASIC_INFO basic{};
        basic.FileAttributes = FILE_ATTRIBUTE_NORMAL;
        if (!SetFileInformationByHandle(attr.get(), FileBasicInfo, &basic, sizeof(basic))) {
            fileError(path, "清除只读属性", GetLastError());
        }
    }
    FILE_DISPOSITION_INFO info{TRUE};
    if (!SetFileInformationByHandle(handle.get(), FileDispositionInfo, &info, sizeof(info))) {
        fileError(path, "清理还原对象", GetLastError());
    }
}

void FileSystemAdapter::remove(const Path& path) const {
    auto name = nativePath(path);
    DWORD attrs = GetFileAttributesW(name.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        fileError(path, "读取属性", GetLastError());
    }
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY ? RemoveDirectoryW(name.c_str())
                                          : DeleteFileW(name.c_str()))) {
        fileError(path, "删除对象", GetLastError());
    }
}

void FileSystemAdapter::publish(const Path& path, FileId expected, const Path& target,
                                const CancelToken& cancel) const {
    auto handle = openAttributes(path, DELETE | FILE_READ_ATTRIBUTES);
    if (identity(handle.get(), path) != expected) {
        throw Error(ErrorCode::CONFLICT, "解包对象已被替换", path);
    }
    auto name = nativePath(target);
    auto bytes = DWORD(name.size() * sizeof(wchar_t));
    std::vector<unsigned char> buffer(sizeof(FILE_RENAME_INFO) + bytes);
    auto info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    info->ReplaceIfExists = FALSE;
    info->FileNameLength = bytes;
    memcpy(info->FileName, name.data(), bytes);
    // 子项被短暂打开时，Windows 可能拒绝目录改名。始终复用已核验的句柄且禁止覆盖。
    constexpr std::array<DWORD, 5> delays{50, 100, 200, 300, 500};
    for (size_t attempt = 0; ; ++attempt) {
        cancel.check();
        if (SetFileInformationByHandle(handle.get(), FileRenameInfo, info, DWORD(buffer.size()))) return;
        const DWORD code = GetLastError();
        if (attempt == delays.size() || (code != ERROR_ACCESS_DENIED &&
            code != ERROR_SHARING_VIOLATION && code != ERROR_LOCK_VIOLATION)) {
            fileError(target, "提交还原对象", code);
        }
        for (DWORD remaining = delays[attempt]; remaining > 0; ) {
            cancel.check();
            const DWORD slice = std::min<DWORD>(remaining, 25);
            Sleep(slice);
            remaining -= slice;
        }
    }
}

Path FileSystemAdapter::commitArchive(const Path& temp, const Path& target,
                                      OverwritePolicy policy) const {
    const auto source = nativePath(temp);
    const auto slash = target.find_last_of("/\\");
    const auto dot = target.find_last_of('.');
    const auto split = dot != Path::npos && (slash == Path::npos || dot > slash)
        ? dot : target.size();
    Path candidate = target;
    for (uint64_t index = 1; ; ++index) {
        const auto destination = nativePath(candidate);
        // 不允许跨卷复制。直接尝试重命名，避免检查与提交之间发生覆盖竞争。
        DWORD flags = policy == OverwritePolicy::REPLACE ? MOVEFILE_REPLACE_EXISTING : 0;
        if (MoveFileExW(source.c_str(), destination.c_str(), flags)) {
            return candidate;
        }
        DWORD code = GetLastError();
        if (policy != OverwritePolicy::UNIQUE ||
            (code != ERROR_ALREADY_EXISTS && code != ERROR_FILE_EXISTS)) {
            fileError(candidate, "提交归档", code);
        }
        candidate = target.substr(0, split) + "-" + std::to_string(index) + target.substr(split);
    }
}

} // namespace bm
