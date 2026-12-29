#include "backup_scheduler.h"
#include "user_lock.h"
#include <algorithm>

namespace bm {
namespace {
auto findTask(std::vector<ScheduleConfig>& configs, const std::string& id) {
    return std::find_if(configs.begin(), configs.end(), [&](const auto& c) { return c.taskId == id; });
}
}

int64_t BackupScheduler::calculateNextRun(const ScheduleConfig& c, int64_t now) {
    if (!c.intervalSeconds) throw Error(ErrorCode::INVALID_ARG, "定时周期不能为零");
    if (!c.enabled) return 0;
    if (c.firstRun > now) return c.firstRun;
    return now + c.intervalSeconds - (now - c.firstRun) % c.intervalSeconds;
}

void BackupScheduler::modify(ScheduleConfig c, uint64_t expected, bool add, bool remove) {
    if (!remove) validateConfig(c);
    std::lock_guard<std::mutex> lock(mutex);
    auto snapshot = store.load();
    if (snapshot.revision != expected) throw Error(ErrorCode::CONFLICT, "配置已变化，请刷新后重试");
    auto& configs = snapshot.configs;
    auto it = findTask(configs, c.taskId);
    bool clear = remove;
    if (add) configs.push_back(c);
    else {
        if (it == configs.end()) throw Error(ErrorCode::NOT_FOUND, "任务不存在", c.taskId);
        clear = clear || it->encrypted != c.encrypted;
        if (remove) configs.erase(it);
        else *it = c;
    }
    store.save(configs, expected);
    if (clear) secrets.erase(c.taskId);
    refresh = true;
    changed.notify_all();
}

std::string BackupScheduler::addSchedule(ScheduleConfig c, uint64_t expected) {
    c.taskId = newTaskId();
    modify(c, expected, true, false);
    return c.taskId;
}

void BackupScheduler::updateSchedule(ScheduleConfig c, uint64_t expected) {
    modify(std::move(c), expected, false, false);
}

void BackupScheduler::removeSchedule(const std::string& id, uint64_t expected) {
    ScheduleConfig c;
    c.taskId = id;
    modify(std::move(c), expected, false, true);
}

void BackupScheduler::setSessionSecret(const std::string& id, std::string_view password) {
    std::lock_guard<std::mutex> state(lifecycle);
    if (!schedulerThread.joinable()) throw Error(ErrorCode::INVALID_ARG, "请先启动调度器");
    std::lock_guard<std::mutex> lock(mutex);
    reload();
    auto it = findTask(current.configs, id);
    if (it == current.configs.end() || !it->encrypted) throw Error(ErrorCode::INVALID_ARG, "未找到加密任务");
    if (password.empty()) secrets.erase(id);
    else secrets[id] = std::make_shared<SessionSecret>(password);
}

void BackupScheduler::reload() {
    auto updated = store.load();
    auto now = std::time(nullptr);
    for (auto& config : updated.configs) {
        auto old = findTask(current.configs, config.taskId);
        if (old != current.configs.end() && old->enabled == config.enabled &&
            old->firstRun == config.firstRun && old->intervalSeconds == config.intervalSeconds) {
            config.nextRunTime = old->nextRunTime;
        } else config.nextRunTime = calculateNextRun(config, now);
    }
    for (auto it = secrets.begin(); it != secrets.end();) {
        auto found = findTask(updated.configs, it->first);
        if (found == updated.configs.end() || !found->encrypted) it = secrets.erase(it);
        else ++it;
    }
    current = std::move(updated);
}

ScheduleSnapshot BackupScheduler::listSchedules() {
    std::lock_guard<std::mutex> lock(mutex);
    reload();
    return current;
}

void BackupScheduler::start() {
    std::lock_guard<std::mutex> state(lifecycle);
    if (schedulerThread.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(mutex);
        stopRequested = false;
        current = {};
    }
    std::promise<void> startup;
    auto ready = startup.get_future();
    schedulerThread = std::thread(&BackupScheduler::schedulerLoop, this, std::move(startup));
    try { ready.get(); }
    catch (...) {
        schedulerThread.join();
        throw;
    }
}

void BackupScheduler::stop() {
    std::lock_guard<std::mutex> state(lifecycle);
    if (!schedulerThread.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(mutex);
        stopRequested = true;
        changed.notify_all();
    }
    schedulerThread.join();
    std::lock_guard<std::mutex> lock(mutex);
    secrets.clear();
    current = {};
}

void BackupScheduler::log(ExecutionRecord record) noexcept {
    try { records.append(std::move(record)); } catch (...) {}
}

void BackupScheduler::schedulerLoop(std::promise<void> started) {
    try {
        UserLock exclusive(L"scheduler", 0);
        std::unique_lock<std::mutex> lock(mutex);
        reload();
        workerThread = std::thread(&BackupScheduler::workerLoop, this);
        started.set_value();
        while (!stopRequested) {
            auto deadline = std::chrono::system_clock::now() + std::chrono::seconds(1);
            try {
                reload();
                auto now = std::time(nullptr);
                for (auto& c : current.configs) {
                    if (!c.enabled) continue;
                    if (c.nextRunTime <= now) {
                        if (store.load().revision != current.revision) {
                            refresh = true;
                            break;
                        }
                        c.nextRunTime = calculateNextRun(c, now);
                        if (workerBusy) log({now, c.taskId, ErrorCode::BUSY, "定时工作线程忙碌，跳过本次"});
                        else {
                            job = c;
                            jobSecret = secrets.count(c.taskId) ? secrets.at(c.taskId) : nullptr;
                            workerBusy = true;
                            changed.notify_all();
                        }
                    }
                    deadline = std::min(deadline, std::chrono::system_clock::from_time_t(c.nextRunTime));
                }
            } catch (...) {
                log({0, {}, ErrorCode::IO, "无法读取任务配置，暂停分派"});
            }
            changed.wait_until(lock, deadline, [&] { return stopRequested || refresh; });
            refresh = false;
        }
        lock.unlock();
        workerThread.join();
    } catch (...) {
        try { started.set_exception(std::current_exception()); } catch (...) {}
    }
}

void BackupScheduler::workerLoop() {
    std::unique_lock<std::mutex> lock(mutex);
    for (;;) {
        changed.wait(lock, [&] { return stopRequested || job.has_value(); });
        if (!job) break;
        auto config = std::move(*job);
        auto secret = std::move(jobSecret);
        job.reset();
        lock.unlock();
        try { triggerTask(config, std::move(secret)); }
        catch (...) { log({0, config.taskId, ErrorCode::IO, "定时执行或记录失败"}); }
        lock.lock();
        workerBusy = false;
    }
}

void BackupScheduler::triggerTask(const ScheduleConfig& config, std::shared_ptr<SessionSecret> secret) {
    ProgressReporter progress;
    auto result = runAutomatic(config, secret ? secret->get() : std::string_view{}, backups, progress);
    records.append(result);
    if (result.code != ErrorCode::OK || (!config.retention.maxCount && !config.retention.maxAgeDays)) return;
    auto snapshot = store.load();
    auto it = findTask(snapshot.configs, config.taskId);
    if (it == snapshot.configs.end() || serializeConfig(*it) != serializeConfig(config)) {
        log({0, config.taskId, ErrorCode::CONFLICT, "任务已变更，跳过淘汰"});
        return;
    }
    auto report = retention.prune(config.archiveDir, config.taskId, config.retention, result);
    for (auto& path : report.deleted) log({0, config.taskId, ErrorCode::OK, "已淘汰 " + path});
    for (auto& path : report.skipped) log({0, config.taskId, ErrorCode::CONFLICT, "身份不符，保留 " + path});
    for (auto& reason : report.failures) log({0, config.taskId, ErrorCode::IO, reason});
}

} // namespace bm
