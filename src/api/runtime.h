#pragma once

#include "core/automation/realtime_backup_service.h"
#include <memory>
#include <mutex>

namespace bm::api {

class CoreRuntime {
public:
    static CoreRuntime& instance() {
        static CoreRuntime runtime;
        return runtime;
    }
    TaskCoordinator tasks;
    ArchiveFactory archives;
    BackupService backups{tasks, archives};
    struct Automation {
        Automation(const std::string& directory, BackupService& service, TaskCoordinator& coordinator)
            : records(directory), scheduler(directory, service, records), realtime(service, coordinator, records) {}
        ExecutionLog records;
        BackupScheduler scheduler;
        RealtimeBackupService realtime;
    };

    // 用户配置目录不可用时，手动备份、还原和验证仍可运行。
    Automation& automation() {
        std::call_once(initialized, [this] {
            services = std::make_unique<Automation>(applicationDirectory(), backups, tasks);
        });
        return *services;
    }
private:
    CoreRuntime() = default;
    std::once_flag initialized;
    std::unique_ptr<Automation> services;
};

} // namespace bm::api
