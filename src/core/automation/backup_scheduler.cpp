#include "backup_scheduler.h"
#include "user_lock.h"
#include <algorithm>

namespace bm {
namespace {
std::wstring taskName(const std::string& id) {
    return L"task-" + std::wstring(id.begin(), id.end());
}

bool occupied(const wchar_t* name) {
    try { UserLock probe(name, 0); }
    catch (const Error& e) {
        if (e.code() == ErrorCode::BUSY) return true;
        throw;
    }
    return false;
}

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

void BackupScheduler::modify(ScheduleConfig c, uint64_t expected, bool add, bool remove, std::string_view password) {
    if (!remove) validateConfig(c);
    std::lock_guard<std::mutex> lock(mutex);
    auto snapshot = store.load();
    if (snapshot.revision != expected) throw Error(ErrorCode::CONFLICT, "配置已变化，请刷新后重试");
    auto& configs = snapshot.configs;
    auto it = findTask(configs, c.taskId);
    if (!add && it == configs.end()) throw Error(ErrorCode::NOT_FOUND, "任务不存在");
    UserLock exclusive(taskName(c.taskId).c_str(), 0);
    ScheduleConfig previous;
    if (!add) previous = *it;
    if (!add && !remove && previous.realtime != c.realtime)
        throw Error(ErrorCode::CONFLICT, "不能改变任务类型");
    if (!remove && c.encrypted && password.empty()) {
        if (!add && !previous.encrypted) throw Error(ErrorCode::PASSWORD, "请为加密任务提供密码");
        c.credential = previous.credential;
        if (!c.credential.empty()) credentials.read(c);
    }
    else c.credential.clear();
    if (!remove && c.encrypted && !password.empty()) c.credential = credentials.protect(c.taskId, password);
    try {
        if (add) configs.push_back(c);
        else if (remove) configs.erase(it);
        else *it = c;
        store.save(configs, expected);
    } catch (...) {
        if (c.credential != previous.credential) credentials.erase(c);
        throw;
    }
    if (remove || !c.encrypted || !password.empty()) secrets.erase(c.taskId);
    if (c.credential != previous.credential) {
        try { credentials.erase(previous); }
        catch (...) { log({0, c.taskId, ErrorCode::IO, "旧凭据未能清理"}); }
    }
    refresh = true;
    changed.notify_all();
}

std::string BackupScheduler::addSchedule(ScheduleConfig c, uint64_t expected, std::string_view password) {
    c.taskId = newTaskId();
    modify(c, expected, true, false, password);
    return c.taskId;
}

void BackupScheduler::updateSchedule(ScheduleConfig c, uint64_t expected, std::string_view password) {
    modify(std::move(c), expected, false, false, password);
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
    if (!it->credential.empty()) throw Error(ErrorCode::INVALID_ARG, "请编辑任务以更新本地凭据");
    if (password.empty()) secrets.erase(id);
    else secrets[id] = std::make_shared<SessionSecret>(password);
}

void BackupScheduler::reload() {
    auto updated = store.load();
    auto now = std::time(nullptr);
    for (auto& config : updated.configs) {
        if (config.realtime) continue;
        auto old = findTask(current.configs, config.taskId);
        if (old != current.configs.end() && old->enabled == config.enabled &&
            old->firstRun == config.firstRun && old->intervalSeconds == config.intervalSeconds) {
            config.nextRunTime = old->nextRunTime;
        } else config.nextRunTime = calculateNextRun(config, now);
    }
    for (auto it = secrets.begin(); it != secrets.end();) {
        auto found = findTask(updated.configs, it->first);
        if (found == updated.configs.end() || !found->encrypted || !found->credential.empty()) it = secrets.erase(it);
        else ++it;
    }
    current = std::move(updated);
}

ScheduleSnapshot BackupScheduler::listSchedules() {
    std::lock_guard<std::mutex> lock(mutex);
    reload();
    auto snapshot = current;
    snapshot.host = occupied(L"scheduler");
    for (auto& c : snapshot.configs) {
        c.local = active == c.taskId;
        c.running = c.local || occupied(taskName(c.taskId).c_str());
        if (c.local) {
            c.processed = processed;
            c.total = total;
        }
        if (c.encrypted && !secrets.count(c.taskId)) {
            try { credentials.read(c); }
            catch (const Error&) { c.credentialError = true; c.enabled = false; c.nextRunTime = 0; }
        }
    }
    return snapshot;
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
    watches.clear();
    secrets.clear();
    current = {};
}

void BackupScheduler::log(ExecutionRecord record) noexcept {
    try { records.append(std::move(record)); } catch (...) {}
}

void BackupScheduler::pollRealtime() {
    for (auto it = watches.begin(); it != watches.end();) {
        auto c = findTask(current.configs, it->first);
        if (!it->second || c == current.configs.end() || !c->enabled || it->second->signature != serializeConfig(*c))
            it = watches.erase(it);
        else ++it;
    }
    for (const auto& c : current.configs) {
        if (!c.realtime || !c.enabled) continue;
        auto& watch = watches[c.taskId];
        try {
            if (!watch) watch = std::make_unique<RealtimeWatch>(c);
            watch->poll(c);
        } catch (const Error& e) {
            log({0, c.taskId, e.code(), e.what()});
        }
    }
    if (workerBusy || cancellation || watches.empty()) return;
    auto it = watches.upper_bound(lastRealtime);
    for (size_t i = 0; i < watches.size(); ++i, ++it) {
        if (it == watches.end()) it = watches.begin();
        if (!it->second || !it->second->ready(ChangeWindow::Clock::now())) continue;
        job = *findTask(current.configs, it->first);
        lastRealtime = it->first;
        checkBaseline = it->second->take();
        workerBusy = true;
        changed.notify_all();
        break;
    }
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
                    if (!c.enabled || c.realtime) continue;
                    if (c.nextRunTime <= now) {
                        if (store.load().revision != current.revision) {
                            refresh = true;
                            break;
                        }
                        c.nextRunTime = calculateNextRun(c, now);
                        if (workerBusy) log({now, c.taskId, ErrorCode::BUSY, "定时工作线程忙碌，跳过本次"});
                        else {
                            checkBaseline = false;
                            job = c;
                            workerBusy = true;
                            changed.notify_all();
                        }
                    }
                    deadline = std::min(deadline, std::chrono::system_clock::from_time_t(c.nextRunTime));
                }
                pollRealtime();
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
        const bool check = checkBaseline;
        job.reset();
        lock.unlock();
        ExecutionRecord result;
        try { result = triggerTask(config, false, check); }
        catch (const Error& e) {
            result.code = e.code();
            log({0, config.taskId, e.code(), e.what()});
        } catch (...) {
            result.code = ErrorCode::IO;
            log({0, config.taskId, result.code, "自动执行或记录失败"});
        }
        lock.lock();
        auto watch = watches.find(config.taskId);
        if (watch != watches.end() && watch->second && watch->second->signature == serializeConfig(config))
            watch->second->complete(result.code, config.intervalSeconds, check, result.unchanged);
        workerBusy = false;
        // 定时任务即使每秒到期，也在完成后为实时任务留出分派机会。
        if (!watches.empty() && result.code != ErrorCode::BUSY) {
            refresh = true;
            changed.notify_all();
        }
    }
}

void BackupScheduler::setEnabled(const std::string& id, bool enabled, uint64_t expected) {
    std::lock_guard<std::mutex> lock(mutex);
    auto snapshot = store.load();
    if (snapshot.revision != expected) throw Error(ErrorCode::CONFLICT, "配置已变化，请刷新后重试");
    auto it = findTask(snapshot.configs, id);
    if (it == snapshot.configs.end()) throw Error(ErrorCode::NOT_FOUND, "任务不存在");
    if (enabled) FilterEngine::validate(it->filter);
    if (enabled && it->encrypted && !secrets.count(id)) credentials.read(*it);
    it->enabled = enabled;
    store.save(snapshot.configs, expected);
    refresh = true;
    changed.notify_all();
}

void BackupScheduler::cancel(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex);
    if (!cancellation || active != id) throw Error(ErrorCode::NOT_FOUND, "本进程没有执行此任务");
    cancellation->request();
}

void BackupScheduler::execute(const std::string& id) {
    auto snapshot = store.load();
    auto it = findTask(snapshot.configs, id);
    if (it == snapshot.configs.end()) throw Error(ErrorCode::NOT_FOUND, "任务不存在");
    ExecutionRecord result;
    try { result = triggerTask(*it, true); }
    catch (const Error& error) {
        ExecutionRecord failed{std::time(nullptr), id, error.code(), error.what()};
        failed.immediate = true;
        failed.started = failed.time;
        log(std::move(failed));
        throw;
    }
    if (result.code != ErrorCode::OK) throw Error(result.code, result.message);
}

ExecutionRecord BackupScheduler::triggerTask(const ScheduleConfig& config, bool immediate, bool check) {
    const auto& id = config.taskId;
    UserLock exclusive(taskName(id).c_str(), 0);
    auto token = std::make_shared<CancelToken>();
    std::shared_ptr<SessionSecret> secret;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (cancellation || (immediate && workerBusy)) throw Error(ErrorCode::BUSY, "自动任务忙碌");
        auto snapshot = store.load();
        auto it = findTask(snapshot.configs, id);
        if (it == snapshot.configs.end() || serializeConfig(*it) != serializeConfig(config))
            throw Error(ErrorCode::CONFLICT, "任务已修改，跳过本次");
        if (config.encrypted) {
            if (config.credential.empty() && secrets.count(id)) secret = secrets.at(id);
            else {
                try { secret = credentials.read(config); }
                catch (const Error&) {
                    if (config.enabled) {
                        it->enabled = false;
                        store.save(snapshot.configs, snapshot.revision);
                    }
                    throw Error(ErrorCode::PASSWORD, "请编辑任务重新设置密码");
                }
            }
        }
        active = id;
        processed = total = 0;
        cancellation = token;
    }
    struct Completion {
        BackupScheduler& owner;
        ~Completion() {
            std::lock_guard<std::mutex> lock(owner.mutex);
            owner.cancellation.reset();
            owner.active.clear();
        }
    } completion{*this};
    ProgressReporter progress([this](Phase, uint64_t done, uint64_t size, std::string_view) {
        std::lock_guard<std::mutex> lock(mutex);
        processed = done;
        total = size;
    });
    std::optional<ExecutionRecord> previous;
    if (check) {
        auto history = records.history();
        for (auto it = history.rbegin(); it != history.rend(); ++it) {
            if (it->taskId == id && it->code == ErrorCode::OK && !it->archive.empty()) {
                previous = *it;
                break;
            }
        }
    }
    auto result = runAutomatic(config, secret ? secret->get() : std::string_view{}, backups, progress,
                               token.get(), previous ? &*previous : nullptr);
    if (result.unchanged || (config.realtime && !immediate && result.code == ErrorCode::BUSY)) return result;
    result.immediate = immediate;
    records.append(result);
    if (result.code != ErrorCode::OK || (!config.retention.maxCount && !config.retention.maxAgeDays)) return result;
    auto snapshot = store.load();
    auto it = findTask(snapshot.configs, config.taskId);
    if (it != snapshot.configs.end()) it->enabled = config.enabled;
    if (it == snapshot.configs.end() || serializeConfig(*it) != serializeConfig(config)) {
        log({0, config.taskId, ErrorCode::CONFLICT, "任务已变更，跳过淘汰"});
        return result;
    }
    auto report = retention.prune(config.archiveDir, config.taskId, config.retention, result);
    for (auto& path : report.deleted) log({0, config.taskId, ErrorCode::OK, "已淘汰 " + path});
    for (auto& path : report.skipped) log({0, config.taskId, ErrorCode::CONFLICT, "身份不符，保留 " + path});
    for (auto& reason : report.failures) log({0, config.taskId, ErrorCode::IO, reason});
    return result;
}

} // namespace bm
