#pragma once

#include "directory_scanner.h"

namespace bm {

// 旧配置 3 同时包含符号链接与目录联接，5～7 仅供读取并提示修复。
enum class FilterFileType {
    REGULAR = 1, DIRECTORY, LEGACY_LINK, HARDLINK, PIPE, DEVICE, SOCKET, JUNCTION, SYMLINK
};

struct FilterCriteria {
    std::vector<std::string> paths, excludedPaths, names, excludedNames, users;
    std::vector<FilterFileType> types;
    std::optional<uint64_t> minSize, maxSize;
    std::optional<int64_t> after, before;

    bool empty() const noexcept {
        return paths.empty() && excludedPaths.empty() && names.empty() && excludedNames.empty() &&
               users.empty() &&
               types.empty() && !minSize && !maxSize && !after && !before;
    }
};

struct FilterResult {
    std::vector<size_t> indices;
};

class FilterEngine {
public:
    static bool isExplicitlyExcluded(const std::string& path, const FilterCriteria& criteria);
    static void validate(const FilterCriteria& criteria);
    FilterResult apply(const std::vector<ScannedEntry>& entries, const FilterCriteria& criteria,
                       const std::string& root, const CancelToken& cancel) const;
private:
    static bool matches(const ScannedEntry& entry, const FilterCriteria& criteria);
    static void resolveDependencies(const std::vector<ScannedEntry>& entries, const std::string& root,
                                    std::vector<bool>& selected, const std::vector<bool>& excluded,
                                    const CancelToken& cancel);
};

} // namespace bm
