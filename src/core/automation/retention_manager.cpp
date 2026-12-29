#include "retention_manager.h"
#include <algorithm>
#include <set>
#include <regex>

namespace bm {

PruneReport RetentionManager::prune(const std::string& archiveDir, const std::string& taskId,
                                     RetentionPolicy policy, const ExecutionRecord& protectedArchive) {
    PruneReport report;
    if (!policy.maxAgeDays && !policy.maxCount) return report;
    if (taskId.empty() || protectedArchive.taskId != taskId || protectedArchive.code != ErrorCode::OK ||
        protectedArchive.archive.empty()) throw Error(ErrorCode::CONFLICT, "缺少受保护归档");
    FileSystemAdapter disk;
    auto guard = disk.lockDirectory(archiveDir);
    auto dir = disk.absolutePath(archiveDir);
    auto current = disk.openRead(protectedArchive.archive);
    if (disk.identity(current.get(), protectedArchive.archive) != protectedArchive.identity) {
        throw Error(ErrorCode::CONFLICT, "本次归档已被替换");
    }
    auto history = log.history();
    std::set<FileId> seen;
    std::regex pattern(R"(-([a-fA-F0-9-]{36})-[0-9]{8}-[0-9]{6}(-[0-9]+)?\.bkm$)");
    size_t rank = 0;
    for (auto it = history.rbegin(); it != history.rend(); ++it) {
        auto& item = *it;
        if (item.taskId != taskId || item.code != ErrorCode::OK || item.archive.empty()) continue;
        auto path = std::filesystem::u8path(item.archive);
        auto name = path.filename().u8string();
        std::smatch match;
        if (path.parent_path().u8string() != dir || !std::regex_search(name, match, pattern) ||
            match[1].str() != taskId || !seen.insert(item.identity).second) continue;
        try {
            if (!disk.exists(item.archive)) continue;
            auto info = disk.fileInfo(item.archive);
            if (info.type != EntryType::REGULAR || info.id != item.identity) {
                report.skipped.push_back(item.archive);
                continue;
            }
            ++rank;
            if (rank == 1 || item.identity == protectedArchive.identity) continue;
            bool old = policy.maxAgeDays &&
                item.time < protectedArchive.time - int64_t(policy.maxAgeDays) * 86400;
            if (old || (policy.maxCount && rank > policy.maxCount)) report.candidates.push_back(item);
        } catch (const Error& e) {
            report.failures.push_back(item.archive + " " + e.what());
        }
    }
    for (auto i = report.candidates.rbegin(); i != report.candidates.rend(); ++i) {
        try {
            disk.removeArchive(i->archive, i->identity);
            report.deleted.push_back(i->archive);
        } catch (const Error& e) {
            report.failures.push_back(i->archive + " " + e.what());
        }
    }
    return report;
}

} // namespace bm
