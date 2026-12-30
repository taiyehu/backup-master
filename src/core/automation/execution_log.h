#pragma once

#include "schedule_store.h"
#include <deque>

namespace bm {

struct ExecutionRecord {
    int64_t time{};
    std::string taskId;
    ErrorCode code{};
    std::string message, archive;
    FileId identity{};
    int64_t started{};
    bool immediate{};
    std::string baseline;
    bool unchanged{};
};

class ExecutionLog {
public:
    explicit ExecutionLog(std::string directory);
    void append(ExecutionRecord record);
    std::vector<ExecutionRecord> queryRecent(size_t limit = 100) const;
    std::vector<ExecutionRecord> history() const;
private:
    std::string path;
    mutable std::mutex mutex;
    mutable std::deque<ExecutionRecord> recent;
};

std::string archiveName(const ScheduleConfig& config, int64_t now);
ExecutionRecord runAutomatic(const ScheduleConfig& config, std::string_view password,
                             BackupService& backups, ProgressReporter& progress, CancelToken* token = nullptr,
                             const ExecutionRecord* previous = nullptr);

} // namespace bm
