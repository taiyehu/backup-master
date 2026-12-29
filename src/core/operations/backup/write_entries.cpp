#include "backup_service.h"
#include "core/archive/stream/file_stream.h"

namespace bm::detail {
namespace {

// 第一次读只计算校验值，回绕后才累计实际写入进度。
class BackupSource final : public IByteSource {
public:
    BackupSource(FileHandle& file, const ScannedEntry& item, ProgressReporter& reporter,
                 uint64_t& processed, uint64_t total)
        : input(file, item.diskPath), path(item.entry.path), progress(reporter),
          done(processed), expected(total) {}

    void rewind() override {
        input.rewind();
        copying = true;
    }

    size_t read(void* buffer, size_t capacity) override {
        size_t n = input.read(buffer, capacity);
        if (n) {
            if (copying) done += n;
            progress.report(Phase::WRITE, done, expected, path);
        }
        return n;
    }

private:
    FileByteSource input;
    const std::string& path;
    ProgressReporter& progress;
    uint64_t& done;
    uint64_t expected;
    bool copying{};
};

} // namespace

uint64_t writeEntries(const std::vector<ScannedEntry>& entries, ArchiveWriter& writer,
                      ProgressReporter& progress, const CancelToken& cancel) {
    FileSystemAdapter disk;
    uint64_t total = 0, done = 0;
    for (const auto& item : entries) {
        if (item.entry.dataLen > UINT64_MAX - total) throw Error(ErrorCode::IO, "备份总长度溢出");
        total += item.entry.dataLen;
    }
    progress.report(Phase::WRITE, 0, total, {});
    for (const auto& item : entries) {
        cancel.check();
        if (item.entry.type == EntryType::REGULAR) {
            auto file = disk.openRead(item.diskPath);
            BackupSource source(file, item, progress, done, total);
            writer.writeEntry(item.entry, &source, cancel);
        } else {
            writer.writeEntry(item.entry, nullptr, cancel);
            done += item.entry.dataLen;
        }
    }
    progress.report(Phase::WRITE, done, total, {}, true);
    cancel.check();
    return done;
}

} // namespace bm::detail
