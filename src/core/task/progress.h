#pragma once

#include "core/common/error.h"
#include <atomic>
#include <chrono>
#include <functional>
#include <optional>
#include <string_view>

namespace bm {

class CancelToken {
public:
    void request() noexcept { cancelled.store(true); }
    bool isCancelled() const noexcept { return cancelled.load(); }

    void check() const {
        if (isCancelled()) {
            throw Error(ErrorCode::CANCELLED, "操作已取消");
        }
    }

private:
    std::atomic<bool> cancelled{false};
};

enum class Phase { VALIDATE, SCAN, WRITE, RESTORE, VERIFY, CLEANUP };

// 每个请求独占一个上报器，路径视图仅在同步回调中有效。
class ProgressReporter {
public:
    using Clock = std::chrono::steady_clock;
    using Callback = std::function<void(Phase, uint64_t, uint64_t, std::string_view)>;

    explicit ProgressReporter(Callback callback = {},
                              std::function<Clock::time_point()> clock = Clock::now)
        : callback_(std::move(callback)), clock_(std::move(clock)) {}

    void setTotal(uint64_t bytes) noexcept { total = bytes; }

    void reportPhase(Phase phase) {
        report(phase, 0, total, {});
    }

    // 扫描时总量未知，显式完成通知也适用于空任务。
    void report(Phase phase, uint64_t processed, uint64_t expected,
                std::string_view currentPath, bool completed = false) {
        total = expected;
        if (!callback_) {
            return;
        }
        const auto now = clock_();
        if (lastPhase == phase && !completed && !(total && processed >= total) &&
            now - lastTime < std::chrono::milliseconds(100)) {
            return;
        }
        lastTime = now;
        lastPhase = phase;
        callback_(phase, processed, total, currentPath);
    }

private:
    Callback callback_;
    std::function<Clock::time_point()> clock_;
    uint64_t total = 0;
    Clock::time_point lastTime{};
    std::optional<Phase> lastPhase;
};

} // namespace bm
