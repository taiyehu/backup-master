#include "special_file_handler.h"
#include "core/common/path_validator.h"
#include <winioctl.h>
#include <cstring>

namespace bm {
namespace {
void createJunction(const std::string& path, const std::wstring& target,
                    const std::function<void(const std::string&)>& onCreated) {
    if (target.size() < 3 || target[1] != L':' || target[2] != L'\\') {
        throw Error(ErrorCode::FORMAT, "联接目标必须是本地绝对路径", path);
    }
    const auto substitute = L"\\??\\" + target;
    const size_t bytes = 16 + (substitute.size() + target.size() + 2) * sizeof(wchar_t);
    if (bytes > MAXIMUM_REPARSE_DATA_BUFFER_SIZE) throw Error(ErrorCode::FORMAT, "联接目标过长", path);
    struct Header {
        DWORD tag;
        WORD length, reserved, offset, substituteLength, printOffset, printLength;
    };
    static_assert(sizeof(Header) == 16);
    Header header{IO_REPARSE_TAG_MOUNT_POINT, WORD(bytes - 8), 0, 0, WORD(substitute.size() * 2),
                  WORD((substitute.size() + 1) * 2), WORD(target.size() * 2)};
    std::vector<uint8_t> data(bytes);
    std::memcpy(data.data(), &header, sizeof(header));
    std::memcpy(data.data() + 16, substitute.data(), header.substituteLength);
    std::memcpy(data.data() + 16 + header.printOffset, target.data(), header.printLength);
    FileSystemAdapter disk;
    disk.createDirectory(path);
    onCreated(path);
    auto handle = disk.openAttributes(path, GENERIC_WRITE);
    DWORD returned{};
    if (!DeviceIoControl(handle.get(), FSCTL_SET_REPARSE_POINT, data.data(), DWORD(bytes),
                         nullptr, 0, &returned, nullptr)) fileError(path, "创建目录联接", GetLastError());
}
} // namespace

bool SpecialFileHandler::isSupported(EntryType type) noexcept {
    return type == EntryType::REGULAR || type == EntryType::DIRECTORY ||
           type == EntryType::SYMLINK || type == EntryType::HARDLINK;
}

void SpecialFileHandler::restore(const ArchiveEntry& entry, const std::string& root,
                                 const std::function<void(const std::string&)>& onCreated) {
    if (entry.type != EntryType::SYMLINK && entry.type != EntryType::HARDLINK) {
        throw Error(ErrorCode::UNSUPPORTED, "平台不支持该特殊文件", entry.path);
    }
    if (!entry.linkTarget) throw Error(ErrorCode::FORMAT, "缺少链接目标", entry.path);
    auto path = PathValidator::checkDestinationBoundary(root, entry.path);
    auto name = FileSystemAdapter::nativeName(path);
    if (entry.type == EntryType::HARDLINK) {
        PathValidator::validateRelativePath(*entry.linkTarget);
        auto target = root + "/" + *entry.linkTarget;
        FileSystemAdapter disk;
        auto file = disk.openRead(target);
        if (!PathValidator::within(disk.finalPath(root), disk.finalPath(target))) {
            throw Error(ErrorCode::FORMAT, "硬链接目标越界", entry.path);
        }
        if (!CreateHardLinkW(name.c_str(), FileSystemAdapter::nativeName(target).c_str(), nullptr)) {
            fileError(path, "创建硬链接", GetLastError());
        }
    } else {
        auto target = PathValidator::decode(*entry.linkTarget);
        if (entry.junction) return createJunction(path, target, onCreated);
        DWORD flags = entry.directoryLink ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
        if (!CreateSymbolicLinkW(name.c_str(), target.c_str(), flags | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
            auto code = GetLastError();
            if (code != ERROR_INVALID_PARAMETER) fileError(path, "创建符号链接", code);
            if (!CreateSymbolicLinkW(name.c_str(), target.c_str(), flags)) fileError(path, "创建符号链接", GetLastError());
        }
    }
    onCreated(path);
}

} // namespace bm
