#pragma once

#include "retention_manager.h"
#include "realtime_watch.h"
#include <condition_variable>
#include <thread>
#include <map>
#include "credential_store.h"
#include <future>

namespace bm {

class BackupScheduler {
public:
    BackupScheduler(std::string directory, BackupService& service, ExecutionLog& log)
        : store(directory), credentials(std::move(directory)), backups(service), records(log), retention(log) {}
    ~BackupScheduler() { stop(); }
    void start();
    void stop();
    ScheduleSnapshot listSchedules();
    std::string addSchedule(ScheduleConfig config, uint64_t expected, std::string_view password = {});
    void updateSchedule(ScheduleConfig config, uint64_t expected, std::string_view password = {});
    void removeSchedule(const std::string& id, uint64_t expected);
    void setSessionSecret(const std::string& id, std::string_view password);
    void setEnabled(const std::string& id, bool enabled, uint64_t expected);
    void execute(const std::string& id);
    void cancel(const std::string& id);
    static int64_t calculateNextRun(const ScheduleConfig& config, int64_t now);

private:
    void modify(ScheduleConfig config, uint64_t expected, bool add, bool remove, std::string_view password = {});
    void schedulerLoop(std::promise<void> started);
    void workerLoop();
    ExecutionRecord triggerTask(const ScheduleConfig& config, bool immediate, bool check = false);
    void pollRealtime();
    void reload();
    void log(ExecutionRecord record) noexcept;

    ScheduleStore store;
    CredentialStore credentials;
    BackupService& backups;
    ExecutionLog& records;
    RetentionManager retention;
    std::mutex lifecycle, mutex;
    std::condition_variable changed;
    std::thread schedulerThread, workerThread;
    bool stopRequested{}, workerBusy{}, refresh{};
    ScheduleSnapshot current;
    std::optional<ScheduleConfig> job;
    std::map<std::string, std::unique_ptr<RealtimeWatch>> watches;
    std::string lastRealtime;
    bool checkBaseline{};
    std::string active;
    std::shared_ptr<CancelToken> cancellation;
    uint64_t processed{}, total{};
    std::map<std::string, std::shared_ptr<SessionSecret>> secrets;
};

} // namespace bm
