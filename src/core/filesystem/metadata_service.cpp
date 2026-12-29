#include "metadata_service.h"
#include "core/common/error.h"
#include <sddl.h>
#include <cstring>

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
    if (!SetKernelObjectSecurity(handle, DACL_SECURITY_INFORMATION, &descriptor)) {
        fileError(path, "还原访问权限", GetLastError());
    }
}
} // namespace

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
    try {
        file = disk.openAttributes(path, READ_CONTROL);
    } catch (const Error& e) {
        if (e.code() == ErrorCode::IO) return m;
        throw;
    }
    DWORD needed{};
    GetKernelObjectSecurity(file.get(), security, nullptr, 0, &needed);
    if (!needed) return m;
    m.dacl.resize(needed);
    if (!GetKernelObjectSecurity(file.get(), security, m.dacl.data(), needed, &needed)) {
        m.dacl.clear();
        return m;
    }
    PSID sid{};
    BOOL inherited{};
    if (GetSecurityDescriptorOwner(m.dacl.data(), &sid, &inherited)) m.ownerSid = sidText(sid);
    if (GetSecurityDescriptorGroup(m.dacl.data(), &sid, &inherited)) m.groupSid = sidText(sid);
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
    apply([&] {
        auto file = disk.openAttributes(path, FILE_WRITE_ATTRIBUTES);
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
    });
    if (!m.ownerSid.empty() || !m.groupSid.empty()) apply([&] {
        auto current = readMetadata(path);
        if (current.ownerSid == m.ownerSid && current.groupSid == m.groupSid) return;
        auto file = disk.openAttributes(path, WRITE_OWNER);
        restoreSid(file.get(), m.ownerSid, true, path);
        restoreSid(file.get(), m.groupSid, false, path);
    });
    if (!m.dacl.empty()) apply([&] {
        auto file = disk.openAttributes(path, WRITE_DAC);
        restoreAcl(file.get(), m.dacl, path);
    });
    return warning;
}

} // namespace bm
