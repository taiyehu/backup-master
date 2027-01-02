#include "filter_engine.h"
#include "core/common/path_validator.h"
#include <algorithm>
#include <filesystem>
#include <sddl.h>

namespace bm {
namespace {
namespace fs = std::filesystem;

std::wstring wide(const std::string& path) {
    return fs::u8path(path).make_preferred().wstring();
}

bool equal(std::wstring_view a, std::wstring_view b) {
    return a.size() == b.size() && CompareStringOrdinal(a.data(), int(a.size()), b.data(),
                                                        int(b.size()), TRUE) == CSTR_EQUAL;
}

bool underAny(const std::string& path, const std::vector<std::string>& paths) {
    auto text = wide(path);
    for (auto& prefix : paths) {
        if (PathValidator::within(wide(prefix), text)) return true;
    }
    return false;
}

bool glob(std::wstring_view text, std::wstring_view pattern) {
    size_t i = 0, j = 0, star = pattern.npos, retry = 0;
    while (i < text.size()) {
        if (j < pattern.size() && pattern[j] == L'*') {
            star = j++;
            retry = i;
        } else if (j < pattern.size() && (pattern[j] == L'?' || equal(text.substr(i, 1), pattern.substr(j, 1)))) {
            ++i;
            ++j;
        } else if (star != pattern.npos) {
            j = star + 1;
            i = ++retry;
        } else return false;
    }
    while (j < pattern.size() && pattern[j] == L'*') ++j;
    return j == pattern.size();
}

bool matchesName(const std::wstring& name, const std::vector<std::string>& patterns) {
    return std::any_of(patterns.begin(), patterns.end(), [&](const auto& pattern) {
        return glob(name, PathValidator::decode(pattern));
    });
}

std::wstring accountSid(const std::string& user) {
    if (user == "@current") {
        HANDLE token{};
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            throw Error(ErrorCode::IO, "无法读取当前用户");
        FileHandle handle(token);
        DWORD bytes{};
        GetTokenInformation(token, TokenUser, nullptr, 0, &bytes);
        std::vector<uint8_t> data(bytes);
        LPWSTR text{};
        if (!GetTokenInformation(token, TokenUser, data.data(), bytes, &bytes) ||
            !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid, &text))
            throw Error(ErrorCode::IO, "无法读取当前用户 SID");
        std::unique_ptr<void, decltype(&LocalFree)> owner(text, LocalFree);
        return text;
    }
    auto name = PathValidator::decode(user);
    if (name.rfind(L"S-", 0) == 0) {
        PSID sid{};
        if (!ConvertStringSidToSidW(name.c_str(), &sid)) throw Error(ErrorCode::INVALID_ARG, "SID 无效");
        std::unique_ptr<void, decltype(&LocalFree)> memory(sid, LocalFree);
        LPWSTR canonical{};
        if (!ConvertSidToStringSidW(sid, &canonical)) throw Error(ErrorCode::INVALID_ARG, "SID 无效");
        std::unique_ptr<void, decltype(&LocalFree)> owner(canonical, LocalFree);
        return canonical;
    }
    DWORD bytes{}, chars{};
    SID_NAME_USE use{};
    LookupAccountNameW(nullptr, name.c_str(), nullptr, &bytes, nullptr, &chars, &use);
    if (!bytes) throw Error(ErrorCode::INVALID_ARG, "找不到 Windows 账户");
    std::vector<uint8_t> sid(bytes);
    std::wstring domain(chars, 0);
    LPWSTR text{};
    if (!LookupAccountNameW(nullptr, name.c_str(), sid.data(), &bytes, domain.data(), &chars, &use) ||
        !ConvertSidToStringSidW(sid.data(), &text)) throw Error(ErrorCode::INVALID_ARG, "无法解析 Windows 账户");
    std::unique_ptr<void, decltype(&LocalFree)> owner(text, LocalFree);
    return text;
}
} // namespace

void FilterEngine::validate(const FilterCriteria& c) {
    if ((c.minSize && c.maxSize && *c.minSize > *c.maxSize) ||
        (c.after && c.before && *c.after > *c.before)) {
        throw Error(ErrorCode::INVALID_ARG, "筛选区间起点不能大于终点");
    }
    for (auto type : c.types) {
        if (type >= FilterFileType::PIPE && type <= FilterFileType::SOCKET)
            throw Error(ErrorCode::UNSUPPORTED, "不支持旧文件类型，请编辑筛选条件");
    }
    for (auto& user : c.users) accountSid(user);
    try {
        for (auto paths : {&c.paths, &c.excludedPaths}) {
            for (auto& p : *paths) PathValidator::validateRelativePath(p);
        }
        for (auto patterns : {&c.names, &c.excludedNames})
            for (auto& name : *patterns) PathValidator::decode(name);
    } catch (const Error&) {
        throw Error(ErrorCode::INVALID_ARG, "筛选路径、名称或属主无效");
    }
}

bool FilterEngine::isExplicitlyExcluded(const std::string& path, const FilterCriteria& c) {
    if (!c.excludedPaths.empty() && underAny(path, c.excludedPaths)) return true;
    if (c.excludedNames.empty()) return false;
    // 对已扫描的条目也执行祖先排除，避免依赖补齐重新引入被排除的目录。
    for (const auto& part : fs::u8path(path))
        if (matchesName(part.wstring(), c.excludedNames)) return true;
    return false;
}

bool FilterEngine::matches(const ScannedEntry& item, const FilterCriteria& c) {
    const auto& e = item.entry;
    if (!c.paths.empty() && !underAny(e.path, c.paths)) return false;
    if (!c.types.empty() && std::none_of(c.types.begin(), c.types.end(), [&](auto type) {
        switch (type) {
        case FilterFileType::REGULAR: return e.type == EntryType::REGULAR;
        case FilterFileType::HARDLINK: return e.type == EntryType::REGULAR && item.linkCount > 1;
        case FilterFileType::DIRECTORY: return e.type == EntryType::DIRECTORY;
        case FilterFileType::LEGACY_LINK: return e.type == EntryType::SYMLINK;
        case FilterFileType::SYMLINK: return e.type == EntryType::SYMLINK && !e.junction;
        case FilterFileType::JUNCTION: return e.type == EntryType::SYMLINK && e.junction;
        default: return false;
        }
    })) return false;
    if (!c.names.empty() && !matchesName(fs::u8path(e.path).filename().wstring(), c.names)) return false;
    if ((c.minSize || c.maxSize) && (e.type != EntryType::REGULAR ||
        (c.minSize && e.dataLen < *c.minSize) || (c.maxSize && e.dataLen > *c.maxSize))) return false;
    if ((c.after || c.before || !c.users.empty()) && !e.metadata) return false;
    if (c.after && e.metadata->lastWriteTime < *c.after) return false;
    if (c.before && e.metadata->lastWriteTime > *c.before) return false;
    if (!c.users.empty()) {
        if (e.metadata->ownerSid.empty()) return false;
        auto owner = PathValidator::decode(e.metadata->ownerSid);
        return std::any_of(c.users.begin(), c.users.end(), [&](auto& s) { return equal(owner, PathValidator::decode(s)); });
    }
    return true;
}

void FilterEngine::resolveDependencies(const std::vector<ScannedEntry>& entries, const std::string& root,
                                        std::vector<bool>& selected, const std::vector<bool>& excluded,
                                        const CancelToken& cancel) {
    std::map<std::wstring, size_t, WindowsLess> indices;
    std::vector<size_t> pending;
    for (size_t i = 0; i < entries.size(); ++i) {
        indices.emplace(wide(entries[i].entry.path), i);
        if (selected[i]) pending.push_back(i);
    }
    auto base = wide(root);
    auto include = [&](const std::wstring& key, const std::string& path) {
        auto it = indices.find(key);
        if (it == indices.end()) throw Error(ErrorCode::CONFLICT, "缺少引用目标", path);
        auto index = it->second;
        if (excluded[index]) throw Error(ErrorCode::CONFLICT, "引用目标被显式排除", path);
        if (!selected[index]) {
            selected[index] = true;
            pending.push_back(index);
        }
        return index;
    };
    std::vector<size_t> edges(entries.size(), entries.size());
    while (!pending.empty()) {
        cancel.check();
        auto index = pending.back();
        pending.pop_back();
        auto& e = entries[index].entry;
        auto parent = fs::u8path(e.path).parent_path().make_preferred();
        if (!parent.empty()) include(parent.wstring(), e.path);
        if (!e.linkTarget) continue;
        auto key = wide(*e.linkTarget);
        if (e.type == EntryType::SYMLINK) {
            auto absolute = (fs::path(base) / parent / key).lexically_normal().make_preferred().wstring();
            while (!absolute.empty() && absolute.back() == L'\\') absolute.pop_back();
            if (!PathValidator::within(base, absolute)) continue;
            if (absolute.size() == base.size()) throw Error(ErrorCode::CONFLICT, "链接引用源根目录", e.path);
            key = absolute.substr(base.size() + 1);
        }
        edges[index] = include(key, e.path);
    }
    std::vector<uint8_t> state(edges.size());
    for (size_t i = 0; i < edges.size(); ++i) {
        size_t j = i;
        for (; j < edges.size() && !state[j]; j = edges[j]) state[j] = 1;
        if (j < edges.size() && state[j] == 1) throw Error(ErrorCode::CONFLICT, "链接引用成环", entries[j].entry.path);
        for (j = i; j < edges.size() && state[j] == 1; j = edges[j]) state[j] = 2;
    }
}

FilterResult FilterEngine::apply(const std::vector<ScannedEntry>& entries, const FilterCriteria& criteria,
                                 const std::string& root, const CancelToken& cancel) const {
    validate(criteria);
    auto resolved = criteria;
    for (auto& user : resolved.users) user = fs::path(accountSid(user)).u8string();
    std::vector<bool> selected(entries.size()), excluded(entries.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        cancel.check();
        auto& e = entries[i].entry;
        excluded[i] = isExplicitlyExcluded(e.path, criteria);
        selected[i] = !excluded[i] && matches(entries[i], resolved);
    }
    resolveDependencies(entries, root, selected, excluded, cancel);
    FilterResult result;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (selected[i]) result.indices.push_back(i);
    }
    if (result.indices.empty()) throw Error(ErrorCode::FILTER_EMPTY, "没有符合条件的备份条目", root);
    return result;
}

} // namespace bm
