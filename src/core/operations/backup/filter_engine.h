#pragma once

#include "directory_scanner.h"

namespace bm {

struct FilterCriteria {
    std::vector<std::string> paths, excludedPaths, names, users;
    std::vector<EntryType> types;
    std::optional<uint64_t> minSize, maxSize;
    std::optional<int64_t> after, before;

    bool empty() const noexcept {
        return paths.empty() && excludedPaths.empty() && names.empty() && users.empty() &&
               types.empty() && !minSize && !maxSize && !after && !before;
    }
};

struct FilterResult {
    std::vector<size_t> indices;
};

class FilterEngine {
public:
    static void validate(const FilterCriteria& criteria);
    FilterResult apply(const std::vector<ScannedEntry>& entries, const FilterCriteria& criteria,
                       const std::string& root, const CancelToken& cancel) const;
private:
    static bool matches(const ArchiveEntry& entry, const FilterCriteria& criteria);
    static bool isExplicitlyExcluded(const std::string& path, const FilterCriteria& criteria);
    static void resolveDependencies(const std::vector<ScannedEntry>& entries, const std::string& root,
                                    std::vector<bool>& selected, const std::vector<bool>& excluded,
                                    const CancelToken& cancel);
};

} // namespace bm
