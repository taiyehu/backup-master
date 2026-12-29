#include "realtime_backup_service.h"

namespace bm {

RealtimeBackupService::~RealtimeBackupService() {
    stopAll();
}

void RealtimeBackupService::stopAll() {
    for (;;) {
        std::unique_lock<std::mutex> lock(mutex);
        if (sessions.empty()) return;
        auto id = sessions.begin()->first;
        lock.unlock();
        stop(id);
    }
}

uint64_t RealtimeBackupService::start(ScheduleConfig config, std::string_view password,
                                      ProgressReporter progress, std::chrono::milliseconds quiet) {
    validateConfig(config, true);
    if (quiet.count() < 0 || (config.encrypted && password.empty())) {
        throw Error(ErrorCode::INVALID_ARG, "静默时间或实时密码无效");
    }
    config.taskId.clear();
    auto session = std::make_unique<RealtimeSession>();
    session->config = std::move(config);
    session->progress = std::move(progress);
    if (session->config.encrypted) session->secret = std::make_unique<SessionSecret>(password);
    session->quiet = quiet;
    std::lock_guard<std::mutex> lock(mutex);
    auto id = ++nextId;
    auto& s = *session;
    sessions.emplace(id, std::move(session));
    try {
        s.watcher.start(s.config.sourceRoot, [this, &s](DWORD code) { onChange(s, code); });
        s.worker = std::thread(&RealtimeBackupService::workerLoop, this, std::ref(s));
    } catch (...) {
        s.watcher.stop();
        sessions.erase(id);
        throw;
    }
    return id;
}

void RealtimeBackupService::stop(uint64_t id) {
    std::unique_ptr<RealtimeSession> session;
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto it = sessions.find(id);
        if (it == sessions.end()) throw Error(ErrorCode::NOT_FOUND, "实时会话不存在");
        if (it->second->worker.get_id() == std::this_thread::get_id()) {
            throw Error(ErrorCode::BUSY, "不能在进度回调内停止当前会话");
        }
        session = std::move(it->second);
        sessions.erase(it);
    }
    {
        std::lock_guard<std::mutex> lock(session->mutex);
        session->stopping = true;
        session->pendingChange = false;
        session->changed.notify_all();
    }
    coordinator.notifyStop();
    session->watcher.stop();
    session->worker.join();
}

void RealtimeBackupService::record(ExecutionRecord result) noexcept {
    try { records.append(std::move(result)); } catch (...) {}
}

void RealtimeBackupService::onChange(RealtimeSession& s, DWORD error) {
    if (error) record({0, {}, ErrorCode::IO, "目录监测异常，重新检查变化"});
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.stopping) return;
    s.pendingChange = true;
    s.lastChange = std::chrono::steady_clock::now();
    s.changed.notify_one();
}

void RealtimeBackupService::workerLoop(RealtimeSession& s) {
    std::unique_lock<std::mutex> lock(s.mutex);
    while (!s.stopping) {
        s.changed.wait(lock, [&] { return s.stopping || s.pendingChange; });
        if (s.stopping) break;
        auto until = s.lastChange + s.quiet;
        if (std::chrono::steady_clock::now() < until) {
            s.changed.wait_until(lock, until);
            continue;
        }
        s.pendingChange = false;
        lock.unlock();
        auto result = runAutomatic(s.config, s.secret ? s.secret->get() : std::string_view{}, backups, s.progress);
        if (result.code == ErrorCode::BUSY) {
            coordinator.waitUntilAvailable(s.stopping);
            lock.lock();
            s.pendingChange = true;
        } else {
            record(std::move(result));
            lock.lock();
        }
    }
}

} // namespace bm
