#pragma once

#include "schedule_store.h"
#include "core/filesystem/windows_directory_watcher.h"
#include <chrono>
#include <atomic>
#include <algorithm>

namespace bm {

struct ChangeWindow {
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    Time first{}, last{}, earliest{};
    bool pending{}, baseline = true;

    void mark(Time now) {
        if (!pending) first = now;
        last = now;
        pending = true;
    }
    bool ready(Time now) const {
        return now >= earliest && (baseline || (pending &&
            (now - last >= std::chrono::seconds(5) || now - first >= std::chrono::seconds(300))));
    }
};

// 仅宿主调度线程管理监测生命周期，回调不取调度锁，避免停止等待时互锁。
class RealtimeWatch {
public:
    using Clock = ChangeWindow::Clock;
    explicit RealtimeWatch(const ScheduleConfig& config) : signature(serializeConfig(config)) {}

    void poll(const ScheduleConfig& config) {
        auto now = Clock::now();
        if (now < retry) return;
        try {
            auto path = std::filesystem::u8path(config.sourceRoot);
            auto dir = config.singleFile ? path.parent_path().u8string() : config.sourceRoot;
            auto info = FileSystemAdapter{}.fileInfo(dir);
            if (info.type != EntryType::DIRECTORY) throw Error(ErrorCode::IO, "监测目录不可用");
            if (failed.exchange(false) || (watching && info.id != identity)) {
                throw Error(ErrorCode::IO, "监测目录已变化，将重新连接");
            }
            if (!watching) {
                watcher.start(dir, [this](DWORD code) {
                    if (code) failed = true;
                    dirty = true;
                }, config.singleFile ? path.filename().wstring() : std::wstring{});
                identity = info.id;
                watching = true;
                window.baseline = true;
            }
            if (dirty.exchange(false)) window.mark(now);
        } catch (...) {
            watcher.stop();
            watching = false;
            failed = false;
            retry = now + std::chrono::seconds(5);
            throw;
        }
    }

    bool ready(Clock::time_point now) const { return watching && window.ready(now); }

    bool take() {
        bool check = window.baseline;
        window.baseline = false;
        if (!check) window.pending = false;
        return check;
    }

    void complete(ErrorCode code, uint32_t interval, bool check, bool unchanged) {
        if (unchanged) return;
        if (code == ErrorCode::BUSY) {
            if (check) window.baseline = true;
            else if (!window.pending) {
                window.pending = true;
                window.first = window.last = Clock::now() - std::chrono::seconds(5);
            }
            return;
        }
        window.earliest = Clock::now() + std::chrono::seconds(interval);
        if (code == ErrorCode::IO || code == ErrorCode::NOT_FOUND) window.baseline = true;
    }

    const std::string signature;
private:
    ChangeWindow window;
    Clock::time_point retry{};
    bool watching{};
    FileId identity{};
    std::atomic<bool> dirty{}, failed{};
    WindowsDirectoryWatcher watcher;
};

} // namespace bm
