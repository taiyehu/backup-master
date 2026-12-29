#pragma once

#include "retention_manager.h"
#include <condition_variable>
#include <thread>
#include <map>
#include <future>

namespace bm {

class SessionSecret {
public:
    explicit SessionSecret(std::string_view bytes) : value(bytes.begin(), bytes.end()) {}
    ~SessionSecret() noexcept { if (!value.empty()) SecureZeroMemory(value.data(), value.size()); }
    SessionSecret(const SessionSecret&) = delete;
    SessionSecret& operator=(const SessionSecret&) = delete;
    std::string_view get() const { return {value.data(), value.size()}; }
private:
    std::vector<char> value;
};

class BackupScheduler {
public:
    BackupScheduler(std::string directory, BackupService& service, ExecutionLog& log)
        : store(std::move(directory)), backups(service), records(log), retention(log) {}
    ~BackupScheduler() { stop(); }
    void start();
    void stop();
    ScheduleSnapshot listSchedules();
    std::string addSchedule(ScheduleConfig config, uint64_t expected);
    void updateSchedule(ScheduleConfig config, uint64_t expected);
    void removeSchedule(const std::string& id, uint64_t expected);
    void setSessionSecret(const std::string& id, std::string_view password);
    static int64_t calculateNextRun(const ScheduleConfig& config, int64_t now);

private:
    void modify(ScheduleConfig config, uint64_t expected, bool add, bool remove);
    void schedulerLoop(std::promise<void> started);
    void workerLoop();
    void triggerTask(const ScheduleConfig& config, std::shared_ptr<SessionSecret> secret);
    void reload();
    void log(ExecutionRecord record) noexcept;

    ScheduleStore store;
    BackupService& backups;
    ExecutionLog& records;
    RetentionManager retention;
    std::mutex lifecycle, mutex;
    std::condition_variable changed;
    std::thread schedulerThread, workerThread;
    bool stopRequested{}, workerBusy{}, refresh{};
    ScheduleSnapshot current;
    std::optional<ScheduleConfig> job;
    std::shared_ptr<SessionSecret> jobSecret;
    std::map<std::string, std::shared_ptr<SessionSecret>> secrets;
};

} // namespace bm
