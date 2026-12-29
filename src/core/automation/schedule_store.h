#pragma once

#include "core/operations/backup/backup_service.h"
#include <filesystem>
#include <mutex>
#include <ctime>

namespace bm {

struct RetentionPolicy {
    uint32_t maxCount{}, maxAgeDays{};
};

struct ScheduleConfig {
    std::string taskId, name, sourceRoot, archiveDir, namePrefix;
    bool enabled = true, encrypted{};
    int64_t firstRun{}, nextRunTime{};
    uint32_t intervalSeconds{};
    CompressionAlgo compression{};
    OverwritePolicy overwrite{};
    FilterCriteria filter;
    RetentionPolicy retention;
};

struct ScheduleSnapshot {
    uint64_t revision{};
    std::vector<ScheduleConfig> configs;
};

std::string applicationDirectory();
std::string newTaskId();
std::string serializeConfig(const ScheduleConfig& config);
void validateConfig(ScheduleConfig& config, bool realtime = false);

class ScheduleStore {
public:
    explicit ScheduleStore(std::string directory);
    ScheduleSnapshot load() const;
    uint64_t save(const std::vector<ScheduleConfig>& configs, uint64_t expectedRevision);
private:
    ScheduleSnapshot read() const;
    std::string path;
    mutable std::mutex mutex;
};

} // namespace bm
