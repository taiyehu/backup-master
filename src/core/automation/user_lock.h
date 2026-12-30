#pragma once

#include "core/filesystem/file_system_adapter.h"
#include "core/common/error.h"
#include <sddl.h>

namespace bm {

// 命名锁的获取和释放在同一线程完成。进程非正常退出后仍要重新读取并校验磁盘内容。
class UserLock {
public:
    explicit UserLock(const wchar_t* purpose, DWORD timeout = INFINITE) {
        HANDLE raw{};
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) fileError({}, "读取用户令牌", GetLastError());
        FileHandle token(raw);
        DWORD n{};
        GetTokenInformation(raw, TokenUser, nullptr, 0, &n);
        std::vector<uint8_t> bytes(n);
        if (!GetTokenInformation(raw, TokenUser, bytes.data(), n, &n)) fileError({}, "读取用户标识", GetLastError());
        LPWSTR text{};
        if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(bytes.data())->User.Sid, &text)) {
            fileError({}, "转换用户标识", GetLastError());
        }
        std::unique_ptr<void, decltype(&LocalFree)> owner(text, LocalFree);
        auto name = std::wstring(L"Global\\BackupMaster-") + purpose + L"-" + text;
        handle.reset(CreateMutexW(nullptr, FALSE, name.c_str()));
        if (!handle) fileError({}, "创建互斥量", GetLastError());
        auto result = WaitForSingleObject(handle.get(), timeout);
        if (result == WAIT_TIMEOUT) throw Error(ErrorCode::BUSY, "其他进程或任务正在运行");
        if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) fileError({}, "等待互斥量", GetLastError());
    }
    ~UserLock() noexcept { ReleaseMutex(handle.get()); }
private:
    FileHandle handle;
};

} // namespace bm
