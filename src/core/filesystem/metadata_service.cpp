#include "metadata_service.h"
#include "core/common/error.h"
#include <sddl.h>
#include <cstring>
#include <string_view>

namespace bm {
namespace {
constexpr DWORD security = OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;

std::string sidText(PSID sid) {
    LPSTR text{};
    if (!sid || !ConvertSidToStringSidA(sid, &text)) return {};
    std::unique_ptr<void, decltype(&LocalFree)> owner(text, LocalFree);
    return text;
}

void restoreSid(HANDLE handle, const std::string& text, bool owner, const std::string& path) {
    if (text.empty()) return;
    PSID sid{};
    if (!ConvertStringSidToSidA(text.c_str(), &sid)) throw Error(ErrorCode::FORMAT, "属主或组 SID 无效", path);
    std::unique_ptr<void, decltype(&LocalFree)> memory(sid, LocalFree);
    SECURITY_DESCRIPTOR descriptor{};
    InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION);
    if (owner) SetSecurityDescriptorOwner(&descriptor, sid, FALSE);
    else SetSecurityDescriptorGroup(&descriptor, sid, FALSE);
    if (!SetKernelObjectSecurity(handle, owner ? OWNER_SECURITY_INFORMATION : GROUP_SECURITY_INFORMATION,
                                 &descriptor)) fileError(path, "还原属主或组", GetLastError());
}

void restoreAcl(HANDLE handle, const std::vector<uint8_t>& bytes, const std::string& path) {
    SECURITY_DESCRIPTOR_RELATIVE relative{};
    if (bytes.size() < sizeof(relative)) throw Error(ErrorCode::FORMAT, "权限描述符截断", path);
    std::memcpy(&relative, bytes.data(), sizeof(relative));
    auto offset = relative.Dacl;
    if (relative.Revision != SECURITY_DESCRIPTOR_REVISION || !(relative.Control & SE_SELF_RELATIVE) ||
        !(relative.Control & SE_DACL_PRESENT) || offset < sizeof(relative) || offset % 4 ||
        offset > bytes.size() - sizeof(ACL)) throw Error(ErrorCode::FORMAT, "权限描述符无效", path);
    auto acl = reinterpret_cast<PACL>(const_cast<uint8_t*>(bytes.data()) + offset);
    if (acl->AclSize < sizeof(ACL) || acl->AclSize > bytes.size() - offset || !IsValidAcl(acl)) {
        throw Error(ErrorCode::FORMAT, "权限列表无效", path);
    }
    SECURITY_DESCRIPTOR descriptor{};
    InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE);
    constexpr SECURITY_DESCRIPTOR_CONTROL mask = SE_DACL_PROTECTED | SE_DACL_AUTO_INHERITED;
    auto flags = SECURITY_DESCRIPTOR_CONTROL(relative.Control & mask);
    if (flags & SE_DACL_AUTO_INHERITED) flags |= SE_DACL_AUTO_INHERIT_REQ;
    if (!SetSecurityDescriptorControl(&descriptor, mask | SE_DACL_AUTO_INHERIT_REQ, flags) ||
        !SetKernelObjectSecurity(handle, DACL_SECURITY_INFORMATION, &descriptor)) {
        fileError(path, "还原访问权限", GetLastError());
    }
    // 核对实际 ACE 顺序、继承标记及保护位，忽略 ACL 尾部未使用空间。
    DWORD needed{};
    GetKernelObjectSecurity(handle, DACL_SECURITY_INFORMATION, nullptr, 0, &needed);
    std::vector<uint8_t> restored(needed);
    PACL actual{};
    BOOL present{}, defaulted{};
    SECURITY_DESCRIPTOR_CONTROL control{};
    DWORD revision{};
    if (!needed || !GetKernelObjectSecurity(handle, DACL_SECURITY_INFORMATION, restored.data(), needed, &needed) ||
        !GetSecurityDescriptorControl(restored.data(), &control, &revision) ||
        !GetSecurityDescriptorDacl(restored.data(), &present, &actual, &defaulted) ||
        !present || !actual || ((control ^ relative.Control) & mask) ||
        actual->AceCount != acl->AceCount) throw Error(ErrorCode::IO, "还原后权限不一致", path);
    for (DWORD i = 0; i < acl->AceCount; ++i) {
        void *a{}, *b{};
        if (!GetAce(acl, i, &a) || !GetAce(actual, i, &b) ||
            static_cast<ACE_HEADER*>(a)->AceSize != static_cast<ACE_HEADER*>(b)->AceSize ||
            std::memcmp(a, b, static_cast<ACE_HEADER*>(a)->AceSize))
            throw Error(ErrorCode::IO, "还原后权限条目不一致", path);
    }
}

DWORD volumeFlags(HANDLE file, const std::string& path) {
    DWORD flags{};
    if (!GetVolumeInformationByHandleW(file, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0))
        fileError(path, "查询卷能力", GetLastError());
    return flags;
}
} // namespace

std::string MetadataService::backupWarning(const std::string& path, DWORD attributes) const {
    if (attributes & FILE_ATTRIBUTE_ENCRYPTED)
        throw Error(ErrorCode::UNSUPPORTED, "不能备份 EFS 加密对象", path);
    std::string warning;
    if (attributes & FILE_ATTRIBUTE_SPARSE_FILE) warning += "不保留稀疏布局。";
    if (attributes & FILE_ATTRIBUTE_COMPRESSED) warning += "不保留 NTFS 压缩状态。";
    auto file = disk.openAttributes(path, FILE_READ_ATTRIBUTES);
    if (!(volumeFlags(file.get(), path) & FILE_NAMED_STREAMS)) return warning;
    // 从不跟随重解析点的句柄查询，避免沿目录联接探测目标。
    std::vector<uint8_t> buffer(4096);
    while (!GetFileInformationByHandleEx(file.get(), FileStreamInfo, buffer.data(), DWORD(buffer.size()))) {
        auto code = GetLastError();
        if (code == ERROR_HANDLE_EOF || code == ERROR_NO_MORE_FILES) return warning;
        if (code != ERROR_MORE_DATA && code != ERROR_INSUFFICIENT_BUFFER)
            fileError(path, "检查命名数据流", code);
        if (buffer.size() >= 1024 * 1024) return warning + "数据流列表过大，仅备份默认流。";
        buffer.resize(buffer.size() * 2);
    }
    auto stream = reinterpret_cast<FILE_STREAM_INFO*>(buffer.data());
    if (stream->NextEntryOffset ||
        std::wstring_view(stream->StreamName, stream->StreamNameLength / sizeof(wchar_t)) != L"::$DATA")
        warning += "未备份命名数据流（ADS）。";
    return warning;
}

Metadata MetadataService::readMetadata(const std::string& path) const {
    Metadata m;
    auto file = disk.openAttributes(path, FILE_READ_ATTRIBUTES);
    FILE_BASIC_INFO info{};
    if (GetFileInformationByHandleEx(file.get(), FileBasicInfo, &info, sizeof(info))) {
        m.creationTime = info.CreationTime.QuadPart;
        m.lastWriteTime = info.LastWriteTime.QuadPart;
        m.lastAccessTime = info.LastAccessTime.QuadPart;
        m.changeTime = info.ChangeTime.QuadPart;
        m.attributes = info.FileAttributes;
    }
    else fileError(path, "读取时间与属性", GetLastError());
    if (!(volumeFlags(file.get(), path) & FILE_PERSISTENT_ACLS)) return m;
    file = disk.openAttributes(path, READ_CONTROL);
    DWORD needed{};
    GetKernelObjectSecurity(file.get(), security, nullptr, 0, &needed);
    if (!needed) fileError(path, "读取安全描述符大小", GetLastError());
    m.dacl.resize(needed);
    if (!GetKernelObjectSecurity(file.get(), security, m.dacl.data(), needed, &needed)) {
        fileError(path, "读取安全描述符", GetLastError());
    }
    PSID sid{};
    BOOL inherited{};
    if (GetSecurityDescriptorOwner(m.dacl.data(), &sid, &inherited)) m.ownerSid = sidText(sid);
    if (GetSecurityDescriptorGroup(m.dacl.data(), &sid, &inherited)) m.groupSid = sidText(sid);
    if (m.ownerSid.empty() || m.groupSid.empty())
        throw Error(ErrorCode::IO, "读取属主或主组失败", path);
    return m;
}

std::string MetadataService::restoreMetadata(const std::string& path, const Metadata& m,
                                              MetadataMode mode) const {
    if (mode == MetadataMode::NONE) return {};
    std::string warning;
    auto apply = [&](auto action) {
        try { action(); }
        catch (const Error& e) {
            if (mode == MetadataMode::REQUIRE_ALL) throw;
            if (!warning.empty()) warning += "，";
            warning += e.what();
        }
    };
    // 写安全描述符会重新置位归档属性。提前取得句柄，最后恢复时间和属性。
    FileHandle attributes;
    apply([&] { attributes = disk.openAttributes(path, FILE_WRITE_ATTRIBUTES | FILE_READ_ATTRIBUTES); });
    if (!m.ownerSid.empty() || !m.groupSid.empty()) apply([&] {
        auto current = readMetadata(path);
        if (current.ownerSid == m.ownerSid && current.groupSid == m.groupSid) return;
        auto file = disk.openAttributes(path, WRITE_OWNER);
        restoreSid(file.get(), m.ownerSid, true, path);
        restoreSid(file.get(), m.groupSid, false, path);
        current = readMetadata(path);
        if ((!m.ownerSid.empty() && current.ownerSid != m.ownerSid) ||
            (!m.groupSid.empty() && current.groupSid != m.groupSid))
            throw Error(ErrorCode::IO, "还原后属主或主组不一致", path);
    });
    if (!m.dacl.empty()) apply([&] {
        auto file = disk.openAttributes(path, WRITE_DAC | READ_CONTROL);
        restoreAcl(file.get(), m.dacl, path);
    });
    if (attributes) apply([&] {
        auto& file = attributes;
        FILE_BASIC_INFO info{};
        info.CreationTime.QuadPart = m.creationTime;
        info.LastWriteTime.QuadPart = m.lastWriteTime;
        info.LastAccessTime.QuadPart = m.lastAccessTime;
        info.ChangeTime.QuadPart = m.changeTime;
        info.FileAttributes = m.attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN |
            FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED |
            FILE_ATTRIBUTE_TEMPORARY);
        if (!info.FileAttributes && m.attributes) info.FileAttributes = FILE_ATTRIBUTE_NORMAL;
        if (!SetFileInformationByHandle(file.get(), FileBasicInfo, &info, sizeof(info))) {
            fileError(path, "还原时间与属性", GetLastError());
        }
        FILE_BASIC_INFO actual{};
        constexpr DWORD mask = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_READONLY |
                               FILE_ATTRIBUTE_ARCHIVE;
        if (!GetFileInformationByHandleEx(file.get(), FileBasicInfo, &actual, sizeof(actual)) ||
            (m.creationTime && actual.CreationTime.QuadPart != m.creationTime) ||
            (m.lastWriteTime && actual.LastWriteTime.QuadPart != m.lastWriteTime) ||
            (m.attributes && ((actual.FileAttributes ^ m.attributes) & mask)))
            throw Error(ErrorCode::IO, "还原后时间或属性不一致", path);
    });
    return warning;
}

} // namespace bm
