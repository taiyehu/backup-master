#include "credential_store.h"
#include "core/archive/stream/file_stream.h"
#include <dpapi.h>

namespace bm {
namespace {
struct ProtectedBuffer {
    DATA_BLOB blob{};
    ~ProtectedBuffer() {
        if (blob.pbData) {
            SecureZeroMemory(blob.pbData, blob.cbData);
            LocalFree(blob.pbData);
        }
    }
};

DATA_BLOB bytes(std::string_view value) {
    if (value.size() > 65536) throw Error(ErrorCode::INVALID_ARG, "凭据过长");
    return {DWORD(value.size()), reinterpret_cast<BYTE*>(const_cast<char*>(value.data()))};
}
}

std::string CredentialStore::path(const ScheduleConfig& c) const {
    return root + "/" + c.taskId + "-" + c.credential + ".dpapi";
}

std::string CredentialStore::protect(const std::string& id, std::string_view password) {
    auto plain = bytes(password), entropy = bytes(id);
    ProtectedBuffer encrypted;
    if (!CryptProtectData(&plain, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &encrypted.blob))
        throw Error(ErrorCode::IO, "无法保护当前用户凭据");
    FileSystemAdapter disk;
    if (!disk.exists(root)) disk.createDirectory(root);
    auto guard = disk.lockDirectory(root);
    ScheduleConfig c;
    c.taskId = id;
    c.credential = newTaskId();
    auto name = path(c);
    auto file = disk.createWrite(name);
    try {
        FileByteSink sink(file, name);
        sink.write(encrypted.blob.pbData, encrypted.blob.cbData);
        sink.flush();
    } catch (...) {
        file.reset();
        disk.remove(name);
        throw;
    }
    return c.credential;
}

std::shared_ptr<SessionSecret> CredentialStore::read(const ScheduleConfig& c) const {
    if (c.credential.empty()) throw Error(ErrorCode::PASSWORD, "请编辑任务补录密码");
    FileSystemAdapter disk;
    auto guard = disk.lockDirectory(root);
    auto name = path(c);
    auto file = disk.openRead(name);
    FileByteSource source(file, name);
    std::vector<BYTE> buffer(131072);
    auto size = source.read(buffer.data(), buffer.size());
    DATA_BLOB encrypted{DWORD(size), buffer.data()};
    auto entropy = bytes(c.taskId);
    ProtectedBuffer plain;
    if (!size || size == buffer.size() ||
        !CryptUnprotectData(&encrypted, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain.blob)
        || !plain.blob.cbData) throw Error(ErrorCode::PASSWORD, "凭据不可用，请重新设置密码");
    return std::make_shared<SessionSecret>(std::string_view(
        reinterpret_cast<const char*>(plain.blob.pbData), plain.blob.cbData));
}

void CredentialStore::erase(const ScheduleConfig& c) const {
    if (c.credential.empty()) return;
    FileSystemAdapter disk;
    auto guard = disk.lockDirectory(root);
    if (disk.exists(path(c))) disk.remove(path(c));
}
} // namespace bm
