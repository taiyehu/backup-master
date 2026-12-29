#include "schedule_store.h"
#include "user_lock.h"
#include "core/archive/stream/file_stream.h"
#include "core/common/path_validator.h"
#include <openssl/rand.h>
#include <sstream>
#include <iomanip>
#include <set>
#include <algorithm>

namespace bm {
namespace fs = std::filesystem;

std::string applicationDirectory() {
    std::wstring path(32768, 0);
    auto n = GetEnvironmentVariableW(L"LOCALAPPDATA", path.data(), DWORD(path.size()));
    if (!n || n >= path.size()) throw Error(ErrorCode::IO, "无法定位用户数据目录");
    path.resize(n);
    return (fs::path(path) / L"BackupMaster").u8string();
}

std::string newTaskId() {
    unsigned char bytes[16]{};
    if (RAND_bytes(bytes, 16) != 1) throw Error(ErrorCode::INTERNAL, "无法生成任务编号");
    bytes[6] = (bytes[6] & 15) | 64;
    bytes[8] = (bytes[8] & 63) | 128;
    std::ostringstream text;
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) text << '-';
        text << std::hex << std::setw(2) << std::setfill('0') << int(bytes[i]);
    }
    return text.str();
}

namespace {
bool validId(const std::string& id) {
    if (id.size() != 36) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (id[i] != '-') return false;
        } else if (!std::isxdigit(uint8_t(id[i]))) return false;
    }
    return true;
}

void checkFields(const ScheduleConfig& c, bool realtime) {
    if ((!realtime && (c.name.empty() || c.firstRun < 0 || c.firstRun > 253402300799LL ||
                      !c.intervalSeconds)) || c.namePrefix.empty() || c.namePrefix.find('/') != c.namePrefix.npos ||
        c.compression > CompressionAlgo::LZ77 || c.overwrite > OverwritePolicy::FAIL ||
        c.overwrite < OverwritePolicy::UNIQUE) {
        throw Error(ErrorCode::INVALID_ARG, "任务名称、周期、首次执行时间或处理参数无效");
    }
    try {
        PathValidator::validateRelativePath(c.namePrefix);
    } catch (const Error&) {
        throw Error(ErrorCode::INVALID_ARG, "归档前缀无效");
    }
    FilterEngine::validate(c.filter);
}

void require(bool valid) {
    if (!valid) throw Error(ErrorCode::FORMAT, "定时任务配置损坏");
}

ScheduleConfig parseConfig(const std::string& line) {
    ScheduleConfig c;
    auto& f = c.filter;
    int algo{}, policy{};
    std::istringstream in(line);
    in >> c.taskId >> std::quoted(c.name) >> std::quoted(c.sourceRoot) >> std::quoted(c.archiveDir)
       >> std::quoted(c.namePrefix) >> c.enabled >> c.encrypted >> c.firstRun >> c.intervalSeconds
       >> algo >> policy >> c.retention.maxCount >> c.retention.maxAgeDays;
    require(in && validId(c.taskId) && algo >= 0 && algo <= 3 && policy >= 0 && policy <= 2);
    c.compression = CompressionAlgo(algo);
    c.overwrite = OverwritePolicy(policy);
    auto list = [&](auto& values) {
        size_t count{};
        require(bool(in >> count) && count <= line.size());
        for (size_t i = 0; i < count; ++i) {
            std::string value;
            require(bool(in >> std::quoted(value)));
            values.push_back(std::move(value));
        }
    };
    list(f.paths);
    list(f.excludedPaths);
    list(f.names);
    list(f.users);
    size_t types{};
    require(bool(in >> types) && types <= line.size());
    for (size_t i = 0; i < types; ++i) {
        int type{};
        require(bool(in >> type) && type >= 1 && type <= 7);
        f.types.push_back(EntryType(type));
    }
    auto opt = [&](auto& field) {
        bool present{};
        require(bool(in >> present));
        if (present) require(bool(in >> field.emplace()));
    };
    opt(f.minSize);
    opt(f.maxSize);
    opt(f.after);
    opt(f.before);
    require(in.peek() == EOF && serializeConfig(c) == line);
    checkFields(c, false);
    return c;
}
} // namespace

void validateConfig(ScheduleConfig& c, bool realtime) {
    checkFields(c, realtime);
    FileSystemAdapter disk;
    c.sourceRoot = disk.absolutePath(c.sourceRoot);
    c.archiveDir = disk.absolutePath(c.archiveDir);
    auto source = disk.lockDirectory(c.sourceRoot, FILE_LIST_DIRECTORY);
    auto destination = disk.lockDirectory(c.archiveDir, FILE_ADD_FILE);
    if (PathValidator::within(disk.finalPath(c.sourceRoot), disk.finalPath(c.archiveDir))) {
        throw Error(ErrorCode::INVALID_ARG, "归档目录必须位于源目录外", c.archiveDir);
    }
}

std::string serializeConfig(const ScheduleConfig& c) {
    auto& f = c.filter;
    std::ostringstream out;
    out << c.taskId << ' ' << std::quoted(c.name) << ' ' << std::quoted(c.sourceRoot)
        << ' ' << std::quoted(c.archiveDir) << ' ' << std::quoted(c.namePrefix)
        << ' ' << c.enabled << ' ' << c.encrypted << ' ' << c.firstRun << ' ' << c.intervalSeconds
        << ' ' << int(c.compression) << ' ' << int(c.overwrite)
        << ' ' << c.retention.maxCount << ' ' << c.retention.maxAgeDays;
    for (auto values : {&f.paths, &f.excludedPaths, &f.names, &f.users}) {
        out << ' ' << values->size();
        for (auto& value : *values) out << ' ' << std::quoted(value);
    }
    out << ' ' << f.types.size();
    for (auto t : f.types) out << ' ' << int(t);
    auto opt = [&](auto& field) {
        out << ' ' << field.has_value();
        if (field) out << ' ' << *field;
    };
    opt(f.minSize);
    opt(f.maxSize);
    opt(f.after);
    opt(f.before);
    auto text = out.str();
    if (text.find_first_of("\r\n") != text.npos || text.find('\0') != text.npos) {
        throw Error(ErrorCode::INVALID_ARG, "任务参数含非法字符");
    }
    return text;
}

ScheduleStore::ScheduleStore(std::string directory) : path(directory + "/schedules.ini") {}

ScheduleSnapshot ScheduleStore::read() const {
    FileSystemAdapter disk;
    if (!disk.exists(path)) return {};
    auto handle = disk.openRead(path);
    FileByteSource source(handle, path);
    std::string text;
    char buffer[8192];
    while (auto n = source.read(buffer, sizeof(buffer))) text.append(buffer, n);
    std::istringstream in(text);
    std::string line;
    ScheduleSnapshot result;
    size_t count{};
    require(std::getline(in, line) && line == "[schedules]");
    require(std::getline(in, line, '=') && line == "revision" && (in >> result.revision) && in.get() == '\n');
    require(std::getline(in, line, '=') && line == "count" && (in >> count) && in.get() == '\n');
    std::set<std::string> ids;
    while (std::getline(in, line)) {
        auto key = "task" + std::to_string(result.configs.size()) + "=";
        require(line.rfind(key, 0) == 0);
        auto c = parseConfig(line.substr(key.size()));
        require(ids.insert(c.taskId).second);
        result.configs.push_back(std::move(c));
    }
    require(count == result.configs.size() && !text.empty() && text.back() == '\n');
    return result;
}

ScheduleSnapshot ScheduleStore::load() const {
    std::lock_guard<std::mutex> lock(mutex);
    UserLock configLock(L"config");
    return read();
}

uint64_t ScheduleStore::save(const std::vector<ScheduleConfig>& configs, uint64_t expected) {
    std::lock_guard<std::mutex> lock(mutex);
    UserLock configLock(L"config");
    if (read().revision != expected || expected == UINT64_MAX) {
        throw Error(ErrorCode::CONFLICT, "任务配置已变化，请刷新后重试");
    }
    std::ostringstream out;
    out << "[schedules]\nrevision=" << expected + 1 << "\ncount=" << configs.size() << '\n';
    std::set<std::string> ids;
    for (size_t i = 0; i < configs.size(); ++i) {
        auto& c = configs[i];
        checkFields(c, false);
        require(validId(c.taskId) && ids.insert(c.taskId).second);
        out << "task" << i << '=' << serializeConfig(c) << '\n';
    }
    auto text = out.str();
    FileSystemAdapter disk;
    auto dir = fs::u8path(path).parent_path().u8string();
    if (!disk.exists(dir)) disk.createDirectory(dir);
    auto guard = disk.lockDirectory(dir);
    auto tmp = path + ".tmp-" + newTaskId();
    auto handle = disk.createWrite(tmp);
    try {
        FileByteSink sink(handle, tmp);
        sink.write(text.data(), text.size());
        sink.flush();
        handle.reset();
        disk.commitArchive(tmp, path, OverwritePolicy::REPLACE);
    } catch (...) {
        handle.reset();
        try { disk.remove(tmp); } catch (...) {}
        throw;
    }
    return expected + 1;
}

} // namespace bm
