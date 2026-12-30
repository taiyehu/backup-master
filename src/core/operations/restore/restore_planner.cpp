#include "restore_service.h"
#include "core/archive/bkm_format.h"
#include <filesystem>
#include <algorithm>

namespace bm {
namespace fs = std::filesystem;

void RestorePlanner::detectCycles(const std::vector<size_t>& next) {
    // 每个链接最多一个目标，沿链标记，避免在恶意长链上递归。
    std::vector<uint8_t> state(next.size());
    for (size_t i = 0; i < next.size(); ++i) {
        size_t j = i;
        while (j < next.size() && !state[j]) {
            state[j] = 1;
            j = next[j];
        }
        if (j < next.size() && state[j] == 1) throw Error(ErrorCode::FORMAT, "链接引用成环");
        for (j = i; j < next.size() && state[j] == 1; j = next[j]) state[j] = 2;
    }
}

void RestorePlanner::validateDependencies(const RestorePlan& plan) const {
    const auto& entries = plan.entries;
    std::map<std::wstring, size_t, WindowsLess> indices;
    PathValidator paths;
    for (size_t i = 0; i < entries.size(); ++i) {
        auto& e = entries[i];
        paths.insert(e.path, e.type == EntryType::DIRECTORY);
        indices.emplace(fs::u8path(e.path).make_preferred().wstring(), i);
    }
    auto base = fs::u8path(root).make_preferred().wstring();
    auto boundary = (fs::u8path(root) / fs::u8path(plan.subject)).make_preferred().wstring();
    std::vector<size_t> next(entries.size(), entries.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        auto& e = entries[i];
        bool hard = e.type == EntryType::HARDLINK;
        if (!hard && e.type != EntryType::SYMLINK) continue;
        if (!e.linkTarget) throw Error(ErrorCode::FORMAT, "缺少链接目标", e.path);
        auto target = fs::u8path(*e.linkTarget).make_preferred();
        std::wstring key = target.wstring();
        if (!hard) {
            auto link = fs::u8path(root) / fs::u8path(e.path);
            auto absolute = (link.parent_path() / target).lexically_normal().make_preferred().wstring();
            while (!absolute.empty() && absolute.back() == L'\\') absolute.pop_back();
            if (!PathValidator::within(boundary, absolute)) continue;
            if (absolute.size() == boundary.size()) throw Error(ErrorCode::FORMAT, "链接引用根目录", e.path);
            key = absolute.substr(base.size() + 1);
        }
        auto it = indices.find(key);
        if (it == indices.end() || (hard && entries[it->second].type != EntryType::REGULAR)) {
            throw Error(ErrorCode::FORMAT, "链接引用缺失或类型错误", e.path);
        }
        next[i] = it->second;
    }
    detectCycles(next);
}

RestorePlan RestorePlanner::orderEntries(std::vector<ArchiveEntry> entries) {
    RestorePlan plan;
    plan.entries = std::move(entries);
    if (plan.entries.empty()) throw Error(ErrorCode::FORMAT, "归档缺少备份对象");
    plan.subject = plan.entries.front().path;
    for (size_t i = 0; i < plan.entries.size(); ++i) {
        auto& e = plan.entries[i];
        bkm::BkmFormat::validateSubject(e, i == 0);
        switch (e.type) {
        case EntryType::DIRECTORY: plan.directories.push_back(i); break;
        case EntryType::REGULAR:
            plan.files.push_back(i);
            plan.bytes += e.dataLen;
            break;
        case EntryType::HARDLINK:
        case EntryType::SYMLINK: plan.links.push_back(i); break;
        default: throw Error(ErrorCode::UNSUPPORTED, "不支持还原此条目类型", e.path);
        }
    }
    auto depth = [&](size_t i) {
        auto& path = plan.entries[i].path;
        return std::count(path.begin(), path.end(), '/');
    };
    std::stable_sort(plan.directories.begin(), plan.directories.end(),
                     [&](size_t a, size_t b) { return depth(a) < depth(b); });
    return plan;
}

RestorePlan RestorePlanner::buildPlan(std::vector<ArchiveEntry> entries) const {
    auto plan = orderEntries(std::move(entries));
    validateDependencies(plan);
    return plan;
}

RestorePlan RestoreService::preparePlan(FileHandle& file, const RestoreOptions& options,
                                        ProgressReporter& progress, const CancelToken& cancel) const {
    auto reader = archives.createReader(file, options.password, options.archivePath, &cancel);
    std::vector<ArchiveEntry> entries;
    reader->scan(progress, cancel, [&](const ArchiveEntry& e, uint64_t index) {
        if (entries.size() != index) throw Error(ErrorCode::FORMAT, "归档序号不一致", e.path);
        entries.push_back(e);
    });
    return RestorePlanner(options.destDir).buildPlan(std::move(entries));
}

} // namespace bm
