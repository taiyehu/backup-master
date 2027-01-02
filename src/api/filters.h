#pragma once

#include <backup/core.h>
#include "core/operations/backup/filter_engine.h"
#include <charconv>
#include <map>
#include <algorithm>

namespace bm::api {

inline uint64_t number(std::string_view text) {
    uint64_t value{};
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) throw Error(ErrorCode::INVALID_ARG, "数值参数无效");
    return value;
}

inline int64_t fileTime(std::string_view text, bool upper) {
    SYSTEMTIME time{};
    auto part = [&](size_t i, size_t n) { return WORD(number(text.substr(i, n))); };
    if ((text.size() != 10 && text.size() != 19) || text[4] != '-' || text[7] != '-' ||
        (text.size() == 19 && (text[10] != 'T' || text[13] != ':' || text[16] != ':'))) {
        throw Error(ErrorCode::INVALID_ARG, "时间格式应为 YYYY-MM-DD 或 YYYY-MM-DDThh:mm:ss");
    }
    time.wYear = part(0, 4);
    time.wMonth = part(5, 2);
    time.wDay = part(8, 2);
    if (text.size() == 19) {
        time.wHour = part(11, 2);
        time.wMinute = part(14, 2);
        time.wSecond = part(17, 2);
    }
    FILETIME ft{};
    if (!SystemTimeToFileTime(&time, &ft)) throw Error(ErrorCode::INVALID_ARG, "日期或时间无效");
    int64_t result = (int64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    return result + (upper ? (text.size() == 10 ? 86400LL : 1LL) * 10000000 - 1 : 0);
}

inline FilterCriteria parseFilters(const bm_filter* filters, uint32_t count) {
    if (count && !filters) throw Error(ErrorCode::INVALID_ARG, "缺少筛选条件");
    static const std::map<std::string, FilterFileType> types{
        {"file", FilterFileType::REGULAR}, {"dir", FilterFileType::DIRECTORY}, {"symlink", FilterFileType::SYMLINK},
        {"hardlink", FilterFileType::HARDLINK}, {"pipe", FilterFileType::PIPE}, {"device", FilterFileType::DEVICE},
        {"socket", FilterFileType::SOCKET}, {"junction", FilterFileType::JUNCTION}};
    FilterCriteria c;
    for (uint32_t i = 0; i < count; ++i) {
        auto [k, v] = filters[i];
        if (!k || !v || !*v) throw Error(ErrorCode::INVALID_ARG, "筛选值为空");
        std::string_view key(k);
        if (key == "include-path") c.paths.emplace_back(v);
        else if (key == "exclude-path") c.excludedPaths.emplace_back(v);
        else if (key == "name") c.names.emplace_back(v);
        else if (key == "exclude-name") c.excludedNames.emplace_back(v);
        else if (key == "owner") c.users.emplace_back(v);
        else if (key == "type" && types.count(v)) c.types.push_back(types.at(v));
        else if (key == "min-size") c.minSize = std::min(c.minSize.value_or(UINT64_MAX), number(v));
        else if (key == "max-size") c.maxSize = std::max(c.maxSize.value_or(0), number(v));
        else if (key == "after") c.after = std::min(c.after.value_or(INT64_MAX), fileTime(v, false));
        else if (key == "before") c.before = std::max(c.before.value_or(0), fileTime(v, true));
        else throw Error(ErrorCode::INVALID_ARG, "筛选类型或参数无效");
    }
    for (auto paths : {&c.paths, &c.excludedPaths})
        for (auto& path : *paths) std::replace(path.begin(), path.end(), '\\', '/');
    FilterEngine::validate(c);
    return c;
}

} // namespace bm
