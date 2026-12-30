#include "windows_directory_watcher.h"
#include "core/common/error.h"
#include <future>

namespace bm {

void WindowsDirectoryWatcher::issue() {
    operation = {};
    operation.hEvent = event.get();
    ResetEvent(event.get());
    DWORD filters = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                    FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE;
    if (!ReadDirectoryChangesW(directory.get(), buffer.data(), DWORD(buffer.size()), filter.empty(),
                               filters, nullptr, &operation, nullptr)) {
        fileError({}, "监测目录变化", GetLastError());
    }
}

void WindowsDirectoryWatcher::start(const std::string& path, std::function<void(DWORD)> callback,
                                    const std::wstring& filename) {
    if (thread.joinable() || !callback) throw Error(ErrorCode::INVALID_ARG, "监测状态无效");
    filter = filename;
    auto guard = FileSystemAdapter{}.lockDirectory(path, FILE_LIST_DIRECTORY);
    auto name = FileSystemAdapter::nativeName(path);
    HANDLE raw = CreateFileW(name.c_str(), FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_OVERLAPPED, nullptr);
    if (raw == INVALID_HANDLE_VALUE) fileError(path, "打开监测目录", GetLastError());
    directory.reset(raw);
    event.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    stopping.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event || !stopping) fileError(path, "创建监测事件", GetLastError());
    notify = std::move(callback);
    // GUI 的启动线程会立即退出。首个重叠请求也必须由长驻监测线程提交。
    std::promise<void> started;
    auto ready = started.get_future();
    thread = std::thread([this, signal = std::move(started)]() mutable {
        try {
            issue();
        } catch (...) {
            signal.set_exception(std::current_exception());
            return;
        }
        signal.set_value();
        watchLoop();
    });
    try { ready.get(); }
    catch (...) {
        stop();
        throw;
    }
}

bool WindowsDirectoryWatcher::matches(DWORD bytes) const noexcept {
    // 缓冲区溢出或通知异常时保守触发。重命名的旧名和新名均参与比较。
    if (filter.empty() || !bytes || bytes > buffer.size()) return true;
    constexpr size_t header = offsetof(FILE_NOTIFY_INFORMATION, FileName);
    size_t pos = 0;
    while (bytes - pos >= header) {
        auto item = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(buffer.data() + pos);
        if (item->FileNameLength > bytes - pos - header || item->FileNameLength % sizeof(wchar_t)) return true;
        if (CompareStringOrdinal(item->FileName, int(item->FileNameLength / sizeof(wchar_t)),
                                 filter.data(), int(filter.size()), TRUE) == CSTR_EQUAL) return true;
        auto next = item->NextEntryOffset;
        if (!next) return false;
        if (next < header || next % sizeof(DWORD) || next > bytes - pos) return true;
        pos += next;
    }
    return true;
}

void WindowsDirectoryWatcher::watchLoop() noexcept {
    HANDLE waits[]{stopping.get(), event.get()};
    DWORD transferred{};
    auto report = [&](DWORD code) {
        try { notify(code); } catch (...) {}
    };
    while (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
        DWORD code = GetOverlappedResult(directory.get(), &operation, &transferred, FALSE) ? 0 : GetLastError();
        bool relevant = code || matches(transferred);
        // 先重新挂起监测，再通知工作线程，避免回调期间遗漏下一批事件。
        for (;;) {
            try {
                issue();
                break;
            } catch (...) {
                report(ERROR_READ_FAULT);
                if (WaitForSingleObject(stopping.get(), 500) != WAIT_TIMEOUT) return;
            }
        }
        if (relevant) report(code);
    }
    CancelIoEx(directory.get(), &operation);
    GetOverlappedResult(directory.get(), &operation, &transferred, TRUE);
}

void WindowsDirectoryWatcher::stop() noexcept {
    if (thread.joinable()) {
        SetEvent(stopping.get());
        thread.join();
    }
    directory.reset();
    event.reset();
    stopping.reset();
    notify = {};
}

} // namespace bm
