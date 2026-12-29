#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>

namespace bm {

class TaskCoordinator {
public:
    bool tryStartBackup() {
        std::lock_guard<std::mutex> lock(mutex);
        if (busy) {
            return false;
        }
        busy = true;
        return true;
    }

    // 仅由申请成功的备份服务在退出时调用。
    void finishBackup() {
        std::lock_guard<std::mutex> lock(mutex);
        busy = false;
        changed.notify_all();
    }

    void waitUntilAvailable(const std::atomic<bool>& stopRequested) {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [&] { return !busy || stopRequested.load(); });
    }

    // 先设置会话停止标志，再与谓词检查同步，避免丢失通知。
    void notifyStop() {
        std::lock_guard<std::mutex> lock(mutex);
        changed.notify_all();
    }

private:
    std::mutex mutex;
    std::condition_variable changed;
    bool busy = false;
};

} // namespace bm
