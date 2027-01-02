#include "execution_log.h"
#include "user_lock.h"
#include "core/codec/crypto/checksum.h"
#include "core/archive/stream/file_stream.h"
#include <sstream>
#include <iomanip>
#include <algorithm>

namespace bm {

ExecutionLog::ExecutionLog(std::string directory) : path(directory + "/executions.log") {}

std::string archiveName(const ScheduleConfig& c, int64_t now) {
    std::tm time{};
    if (localtime_s(&time, &now)) throw Error(ErrorCode::INVALID_ARG, "执行时间无效");
    std::ostringstream out;
    out << c.archiveDir << "/" << (c.taskId.empty() ? c.namePrefix : c.name) << "-";
    out << std::put_time(&time, "%Y%m%d-%H%M%S") << ".bkm";
    return out.str();
}

namespace {
std::string summary(const ScheduleConfig& config, const std::vector<ScannedEntry>& entries,
                    const CancelToken& cancel) {
    Sha256Hasher hash;
    auto append = [&](const std::string& text) { hash.update(text.c_str(), text.size() + 1); };
    auto stable = config;
    stable.enabled = true;
    append(serializeConfig(stable));
    for (const auto& item : entries) {
        cancel.check();
        const auto& e = item.entry;
        append(e.path);
        append(std::to_string(int(e.type)));
        append(std::to_string(e.dataLen));
        append(e.linkTarget.value_or(""));
        if (e.metadata) {
            append(std::to_string(e.metadata->lastWriteTime));
            append(std::to_string(e.metadata->creationTime));
            append(std::to_string(e.metadata->attributes));
        }
    }
    std::ostringstream out;
    for (auto byte : hash.final()) out << std::hex << std::setfill('0') << std::setw(2) << int(byte);
    return out.str();
}
} // namespace

ExecutionRecord runAutomatic(const ScheduleConfig& c, std::string_view password,
                             BackupService& backups, ProgressReporter& progress, CancelToken* token,
                             const ExecutionRecord* previous) {
    ExecutionRecord result;
    result.taskId = c.taskId;
    result.started = std::time(nullptr);
    try {
        if (c.encrypted && password.empty()) throw Error(ErrorCode::PASSWORD, "缺少会话密码");
        CancelToken cancel;
        FileSystemAdapter disk;
        if (disk.fileInfo(c.sourceRoot).type != (c.singleFile ? EntryType::REGULAR : EntryType::DIRECTORY))
            throw Error(ErrorCode::CONFLICT, "备份源类型已改变，请重新编辑任务");
        auto sourceLock = c.singleFile ? disk.openRead(c.sourceRoot) : disk.lockDirectory(c.sourceRoot, FILE_LIST_DIRECTORY);
        BackupOptions options{c.sourceRoot, archiveName(c, std::time(nullptr)), c.overwrite, c.filter};
        options.archive.compression = c.compression;
        if (c.encrypted) {
            options.archive.cipher = CipherAlgo::AES_256_CBC;
            options.archive.password = password;
        }
        if (c.realtime) {
            options.shouldStore = [&](const auto& entries) {
                result.baseline = summary(c, entries, token ? *token : cancel);
                if (previous && previous->baseline == result.baseline) {
                    try {
                        auto info = disk.fileInfo(previous->archive);
                        result.unchanged = info.type == EntryType::REGULAR && info.id == previous->identity;
                    } catch (const Error&) {} // 原归档缺失或不可访问，需要重建。
                }
                return !result.unchanged;
            };
        }
        auto saved = backups.backup(options, progress, token ? *token : cancel);
        result.archive = saved.archivePath;
        result.identity = saved.identity;
        result.message = saved.warnings.empty() ? "备份成功" : "备份成功，警告：" + saved.warnings;
    } catch (const Error& error) {
        result.code = error.code();
        result.message = result.code == ErrorCode::BUSY ? "任务忙碌，跳过本次" : error.what();
    } catch (...) {
        result.code = ErrorCode::INTERNAL;
        result.message = "自动备份失败";
    }
    result.time = std::time(nullptr);
    return result;
}

void ExecutionLog::append(ExecutionRecord record) {
    std::lock_guard<std::mutex> lock(mutex);
    if (!record.time) record.time = std::time(nullptr);
    for (auto text : {&record.taskId, &record.message, &record.archive}) {
        for (auto& c : *text) {
            if (c == '\n' || c == '\r') c = ' ';
        }
    }
    std::ostringstream line;
    line << record.time << ' ' << std::quoted(record.taskId) << ' ' << int(record.code)
         << ' ' << std::quoted(record.message) << ' ' << std::quoted(record.archive)
         << ' ' << record.identity.first << ' ' << record.identity.second << ' ' << record.started << ' ' << record.immediate;
    if (!record.baseline.empty()) line << ' ' << record.baseline;
    line << '\n';
    auto bytes = line.str();
    UserLock processLock(L"log");
    FileSystemAdapter disk;
    auto dir = std::filesystem::u8path(path).parent_path().u8string();
    if (!disk.exists(dir)) disk.createDirectory(dir);
    auto guard = disk.lockDirectory(dir);
    auto name = FileSystemAdapter::nativeName(path);
    HANDLE raw = CreateFileW(name.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE) fileError(path, "打开执行记录", GetLastError());
    FileHandle handle(raw);
    FileByteSink sink(handle, path);
    sink.write(bytes.data(), bytes.size());
    recent.push_back(std::move(record));
    if (recent.size() > 100) recent.pop_front();
}

std::vector<ExecutionRecord> ExecutionLog::history() const {
    std::lock_guard<std::mutex> lock(mutex);
    UserLock processLock(L"log");
    FileSystemAdapter disk;
    if (!disk.exists(path)) return {};
    auto name = FileSystemAdapter::nativeName(path);
    HANDLE raw = CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE) fileError(path, "读取执行记录", GetLastError());
    FileHandle handle(raw);
    FileByteSource source(handle, path);
    char block[8192];
    std::string text;
    while (auto n = source.read(block, sizeof(block))) text.append(block, n);
    std::vector<ExecutionRecord> records;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        ExecutionRecord r;
        std::istringstream row(line);
        int code{};
        if (in.eof() || !(row >> r.time >> std::quoted(r.taskId) >> code >> std::quoted(r.message)
                  >> std::quoted(r.archive) >> r.identity.first >> r.identity.second) ||
            (row.peek() != EOF && !(row >> r.started >> r.immediate)) || code < 0 || code > int(ErrorCode::INTERNAL)) continue;
        if (row.peek() != EOF && (!(row >> r.baseline) || r.baseline.size() != 64 ||
            r.baseline.find_first_not_of("0123456789abcdef") != std::string::npos || row.peek() != EOF)) continue;
        r.code = ErrorCode(code);
        records.push_back(std::move(r));
    }
    return records;
}

std::vector<ExecutionRecord> ExecutionLog::queryRecent(size_t limit) const {
    auto all = history();
    std::lock_guard<std::mutex> lock(mutex);
    auto n = std::min<size_t>(100, all.size());
    recent.assign(all.end() - n, all.end());
    return {recent.rbegin(), recent.rbegin() + std::min(limit, n)};
}

} // namespace bm
