#pragma once

#include "execution_log.h"

namespace bm {

struct PruneReport {
    std::vector<ExecutionRecord> candidates;
    std::vector<std::string> deleted, failures, skipped;
};

class RetentionManager {
public:
    explicit RetentionManager(ExecutionLog& records) : log(records) {}
    PruneReport prune(const std::string& archiveDir, const std::string& taskId,
                      RetentionPolicy policy, const ExecutionRecord& protectedArchive);
private:
    ExecutionLog& log;
};

} // namespace bm
