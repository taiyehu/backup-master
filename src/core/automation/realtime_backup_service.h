#pragma once

#include "backup_scheduler.h"
#include "core/filesystem/windows_directory_watcher.h"

namespace bm {

class RealtimeBackupService {
public:
    RealtimeBackupService(BackupService& service, TaskCoordinator& tasks, ExecutionLog& log)
        : backups(service), coordinator(tasks), records(log) {}
    ~RealtimeBackupService();
    uint64_t start(ScheduleConfig config, std::string_view password, ProgressReporter progress,
                   std::chrono::milliseconds quiet = std::chrono::milliseconds(500));
    void stop(uint64_t id);
    void stopAll();

private:
    struct RealtimeSession {
        std::mutex mutex;
        std::condition_variable changed;
        std::atomic<bool> stopping{};
        bool pendingChange{};
        std::chrono::steady_clock::time_point lastChange;
        std::chrono::milliseconds quiet{};
        ScheduleConfig config;
        std::unique_ptr<SessionSecret> secret;
        ProgressReporter progress;
        WindowsDirectoryWatcher watcher;
        std::thread worker;
    };

    void onChange(RealtimeSession& session, DWORD error);
    void workerLoop(RealtimeSession& session);
    void record(ExecutionRecord record) noexcept;
    BackupService& backups;
    TaskCoordinator& coordinator;
    ExecutionLog& records;
    std::mutex mutex;
    std::map<uint64_t, std::unique_ptr<RealtimeSession>> sessions;
    uint64_t nextId{};
};

} // namespace bm
