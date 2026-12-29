#include "adapter.h"
#include "filters.h"
#include "runtime.h"
#include <algorithm>
#include <iomanip>
#include <sstream>

namespace {
using namespace bm;
using namespace bm::api;

CoreRuntime::Automation& runtime() { return CoreRuntime::instance().automation(); }

void require(bool valid) {
    if (!valid) throw Error(ErrorCode::INVALID_ARG, "自动化任务参数不完整或无效");
}

ScheduleConfig convert(const bm_schedule_config* c, bool realtime = false) {
    require(hasField(c, offsetof(bm_schedule_config, prefix), sizeof(const char*)));
    require(c->source_root && c->archive_dir && c->prefix && (realtime || c->name));
    ScheduleConfig config;
    if (c->task_id) config.taskId = c->task_id;
    if (c->name) config.name = c->name;
    config.sourceRoot = c->source_root;
    config.archiveDir = c->archive_dir;
    config.namePrefix = c->prefix;
    config.intervalSeconds = readField<uint32_t>(c, offsetof(bm_schedule_config, interval_seconds), 0);
    config.firstRun = readField<int64_t>(c, offsetof(bm_schedule_config, first_run), 0);
    config.enabled = readField<int32_t>(c, offsetof(bm_schedule_config, enabled), 1) != 0;
    config.encrypted = readField<int32_t>(c, offsetof(bm_schedule_config, encrypted), 0) != 0;
    config.retention.maxCount = readField<uint32_t>(c, offsetof(bm_schedule_config, max_count), 0);
    config.retention.maxAgeDays = readField<uint32_t>(c, offsetof(bm_schedule_config, max_age_days), 0);
    auto algo = readField<int32_t>(c, offsetof(bm_schedule_config, compression), 0);
    auto policy = readField<int32_t>(c, offsetof(bm_schedule_config, overwrite), 0);
    require(algo >= 0 && algo <= 3 && policy >= 0 && policy <= 2);
    config.compression = CompressionAlgo(algo);
    config.overwrite = OverwritePolicy(policy);
    config.filter = parseFilters(readField<const bm_filter*>(c, offsetof(bm_schedule_config, filters), nullptr),
                                 readField<uint32_t>(c, offsetof(bm_schedule_config, filter_count), 0));
    return config;
}

using Fields = std::vector<std::pair<std::string, std::string>>;

std::string dateText(int64_t ticks) {
    FILETIME ft{DWORD(ticks), DWORD(ticks >> 32)};
    SYSTEMTIME t{};
    require(FileTimeToSystemTime(&ft, &t));
    char text[32]{};
    sprintf_s(text, "%04u-%02u-%02uT%02u:%02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return text;
}

Fields fields(const FilterCriteria& f) {
    Fields out;
    const char* types[]{"", "file", "dir", "symlink", "hardlink", "pipe", "device", "socket"};
    for (auto& value : f.paths) out.emplace_back("include-path", value);
    for (auto& value : f.excludedPaths) out.emplace_back("exclude-path", value);
    for (auto& value : f.names) out.emplace_back("name", value);
    for (auto& value : f.users) out.emplace_back("owner", value);
    for (auto type : f.types) out.emplace_back("type", types[int(type)]);
    if (f.minSize) out.emplace_back("min-size", std::to_string(*f.minSize));
    if (f.maxSize) out.emplace_back("max-size", std::to_string(*f.maxSize));
    if (f.after) out.emplace_back("after", dateText(*f.after));
    if (f.before) out.emplace_back("before", dateText(*f.before));
    return out;
}

// 列表、子数组和 UTF-8 文本在同一堆块内，调用方只释放顶层。
const char* copyText(char*& dest, const std::string& text) {
    auto start = dest;
    std::memcpy(start, text.c_str(), text.size() + 1);
    dest += text.size() + 1;
    return start;
}

} // namespace

int32_t __cdecl bm_schedule_create(const bm_schedule_config* config, uint64_t expected,
        char id[37], uint64_t* revision, bm_error* error) {
    return invoke(error, [&] {
        require(id && revision);
        auto task = runtime().scheduler.addSchedule(convert(config), expected);
        std::memcpy(id, task.c_str(), 37);
        *revision = expected + 1;
    });
}

int32_t __cdecl bm_schedule_update(const bm_schedule_config* config, uint64_t expected,
        uint64_t* revision, bm_error* error) {
    return invoke(error, [&] {
        require(revision && config && hasField(config, offsetof(bm_schedule_config, task_id), sizeof(char*)) && config->task_id);
        runtime().scheduler.updateSchedule(convert(config), expected);
        *revision = expected + 1;
    });
}

int32_t __cdecl bm_schedule_remove(const char* id, uint64_t expected, uint64_t* revision, bm_error* error) {
    return invoke(error, [&] {
        require(id && revision);
        runtime().scheduler.removeSchedule(id, expected);
        *revision = expected + 1;
    });
}

int32_t __cdecl bm_schedule_set_secret(const char* id, const char* password, bm_error* error) {
    return invoke(error, [&] {
        require(id != nullptr);
        runtime().scheduler.setSessionSecret(id, password ? password : "");
    });
}

int32_t __cdecl bm_scheduler_start(bm_error* error) {
    return invoke(error, [] { runtime().scheduler.start(); });
}

int32_t __cdecl bm_scheduler_stop(bm_error* error) {
    return invoke(error, [] { runtime().scheduler.stop(); });
}

int32_t __cdecl bm_realtime_start(const bm_schedule_config* config, const char* password,
        bm_progress_fn callback, void* data, uint64_t* session, bm_error* error) {
    return invoke(error, [&] {
        require(session != nullptr);
        *session = runtime().realtime.start(convert(config, true), password ? password : "", makeProgress(callback, data));
    });
}

int32_t __cdecl bm_realtime_stop(uint64_t session, bm_error* error) {
    return invoke(error, [=] { runtime().realtime.stop(session); });
}

int32_t __cdecl bm_schedule_list(bm_schedule_list_result** out, bm_error* error) {
    return invoke(error, [&] {
        require(out != nullptr);
        auto snapshot = runtime().scheduler.listSchedules();
        auto records = runtime().records.queryRecent();
        auto& configs = snapshot.configs;
        size_t bytes = sizeof(bm_schedule_list_result) + configs.size() * sizeof(bm_schedule_config);
        std::vector<Fields> filters;
        std::vector<std::string> status;
        size_t count = 0;
        for (auto& c : configs) {
            auto it = std::find_if(records.begin(), records.end(), [&](auto& r) { return r.taskId == c.taskId; });
            status.push_back(it == records.end() ? "" : it->message);
            bytes += c.taskId.size() + c.name.size() + c.sourceRoot.size() + c.archiveDir.size() +
                     c.namePrefix.size() + status.back().size() + 6;
            filters.push_back(fields(c.filter));
            count += filters.back().size();
            for (auto& pair : filters.back()) bytes += pair.first.size() + pair.second.size() + 2;
        }
        auto block = allocateResult(bytes + count * sizeof(bm_filter));
        auto list = new (block.get()) bm_schedule_list_result{};
        auto items = reinterpret_cast<bm_schedule_config*>(list + 1);
        auto args = reinterpret_cast<bm_filter*>(items + configs.size());
        auto text = reinterpret_cast<char*>(args + count);
        *list = {sizeof(*list), snapshot.revision, configs.size(), items};
        for (size_t i = 0; i < configs.size(); ++i) {
            auto& c = configs[i];
            new (items + i) bm_schedule_config{sizeof(*items), copyText(text, c.taskId), copyText(text, c.name),
                copyText(text, c.sourceRoot), copyText(text, c.archiveDir), copyText(text, c.namePrefix),
                c.firstRun, c.intervalSeconds, c.retention.maxCount, c.retention.maxAgeDays,
                c.enabled, c.encrypted, int(c.compression), int(c.overwrite), uint32_t(filters[i].size()),
                args, c.nextRunTime, copyText(text, status[i])};
            for (auto& pair : filters[i]) {
                new (args++) bm_filter{copyText(text, pair.first), copyText(text, pair.second)};
            }
        }
        *out = static_cast<bm_schedule_list_result*>(block.release());
    });
}

int32_t __cdecl bm_execution_log_recent(uint32_t limit, bm_execution_list** out, bm_error* error) {
    return invoke(error, [&] {
        require(out != nullptr);
        auto records = runtime().records.queryRecent(limit);
        size_t bytes = sizeof(bm_execution_list) + records.size() * sizeof(bm_execution_record);
        for (auto& r : records) bytes += r.taskId.size() + r.message.size() + r.archive.size() + 3;
        auto block = allocateResult(bytes);
        auto list = new (block.get()) bm_execution_list{};
        auto items = reinterpret_cast<bm_execution_record*>(list + 1);
        *list = {sizeof(*list), records.size(), items};
        auto text = reinterpret_cast<char*>(items + records.size());
        for (auto& r : records) {
            new (items++) bm_execution_record{r.time, int(r.code), copyText(text, r.taskId),
                copyText(text, r.message), copyText(text, r.archive)};
        }
        *out = static_cast<bm_execution_list*>(block.release());
    });
}
