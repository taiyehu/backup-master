#include "file_fixture.h"
#include "core/operations/restore/restore_service.h"
#include "core/automation/realtime_backup_service.h"

namespace bm::test {

TEST_F(FileFixture, RealtimeMergesWaitsAndStops) {
    TaskCoordinator tasks;
    ArchiveFactory factory;
    BackupService backups(tasks, factory);
    ExecutionLog log(root);
    RealtimeBackupService realtime(backups, tasks, log);
    ScheduleConfig config;
    config.sourceRoot = root + "/src";
    config.archiveDir = root + "/out";
    fs.createDirectory(config.sourceRoot);
    fs.createDirectory(config.archiveDir);
    config.namePrefix = "实时";
    std::atomic<int> calls{};
    auto id = realtime.start(config, {}, ProgressReporter([&](auto, auto, auto, auto) { ++calls; }),
                             std::chrono::milliseconds(120));
    {
        detail::BackupSlot busy(tasks);
        for (int i = 0; i < 8; ++i) put(config.sourceRoot + "/a", std::to_string(i));
        Sleep(300);
        EXPECT_TRUE(fs.enumerate(config.archiveDir).empty());
    }
    for (int i = 0; i < 100 && log.queryRecent().empty(); ++i) Sleep(50);
    ASSERT_EQ(log.queryRecent().size(), 1u);
    EXPECT_GT(calls.load(), 0);
    ASSERT_EQ(fs.enumerate(config.archiveDir).size(), 1u);
    {
        detail::BackupSlot busy(tasks);
        put(config.sourceRoot + "/a", "changed");
        Sleep(250);
        realtime.stop(id);
    }
    auto done = calls.load();
    put(config.sourceRoot + "/a", "stopped");
    Sleep(200);
    EXPECT_EQ(calls.load(), done);
    EXPECT_EQ(fs.enumerate(config.archiveDir).size(), 1u);
    EXPECT_THROW(realtime.stop(id), Error);
    config.archiveDir = config.sourceRoot;
    EXPECT_THROW(realtime.start(config, {}, ProgressReporter{}), Error);
}

TEST(RealtimeTiming, DebounceMaximumAndMinimum) {
    using namespace std::chrono;
    ChangeWindow window;
    auto t = ChangeWindow::Time{};
    EXPECT_TRUE(window.ready(t));
    window.baseline = false;
    window.mark(t);
    EXPECT_FALSE(window.ready(t + seconds(4)));
    EXPECT_TRUE(window.ready(t + seconds(5)));
    window.mark(t + seconds(299));
    EXPECT_FALSE(window.ready(t + seconds(299)));
    EXPECT_TRUE(window.ready(t + seconds(300)));
    window.earliest = t + seconds(360);
    EXPECT_FALSE(window.ready(t + seconds(359)));
    EXPECT_TRUE(window.ready(t + seconds(360)));
}

TEST_F(FileFixture, PersistentRealtimeFileRoundTrip) {
    TaskCoordinator tasks;
    ArchiveFactory factory;
    BackupService backups(tasks, factory);
    ExecutionLog log(root);
    BackupScheduler host(root, backups, log);
    ScheduleConfig c;
    c.realtime = true;
    c.name = "实时文件";
    c.sourceRoot = root + "/data";
    c.archiveDir = root + "/out";
    c.intervalSeconds = 1;
    c.retention.maxCount = 1;
    fs.createDirectory(c.archiveDir);
    put(c.sourceRoot, "first");
    auto id = host.addSchedule(c, 0);
    c.realtime = false;
    EXPECT_THROW(host.addSchedule(c, 1), Error);
    EXPECT_THROW(host.setEnabled(id, false, 0), Error);
    auto versions = [&] {
        std::vector<std::string> paths;
        for (auto& r : log.history())
            if (r.taskId == id && !r.archive.empty()) paths.push_back(r.archive);
        return paths;
    };
    auto waitFor = [&](size_t n) {
        for (int i = 0; i < 180 && versions().size() < n; ++i) Sleep(50);
        return versions().size() == n;
    };
    {
        detail::BackupSlot busy(tasks);
        host.start();
        Sleep(1200);
        EXPECT_TRUE(versions().empty());
    }
    ASSERT_TRUE(waitFor(1));
    host.stop();
    host.start();
    put(root + "/other", "unrelated");
    Sleep(6800);
    EXPECT_EQ(versions().size(), 1u);
    put(c.sourceRoot, "second");
    put(c.sourceRoot, "third");
    ASSERT_TRUE(waitFor(2));
    host.stop();
    EXPECT_EQ(fs.enumerate(c.archiveDir).size(), 1u);
    EXPECT_FALSE(fs.exists(versions().front()));
    ProgressReporter progress;
    CancelToken cancel;
    RestoreService(factory).restore({versions().back(), root + "/restored"}, progress, cancel);
    EXPECT_EQ(get(root + "/restored/data"), "third");
    put(c.sourceRoot, "offline edit");
    host.start();
    ASSERT_TRUE(waitFor(3));
    host.stop();
    RestoreService(factory).restore({versions().back(), root + "/later"}, progress, cancel);
    EXPECT_EQ(get(root + "/later/data"), "offline edit");
    host.removeSchedule(id, 1);
    EXPECT_TRUE(fs.exists(versions().back()));
}

TEST_F(FileFixture, PersistentRealtimeCancelAndReconnect) {
    // 控制首个任务进入写入阶段，避免依赖机器压缩速度。
    struct ControlledStorage final : IBackupStorage {
        explicit ControlledStorage(const ArchiveFactory& factory) : archive(factory) {}
        ArchiveStorage archive;
        mutable std::atomic<bool> waiting{};
        FileHandle prepare(BackupOptions& options, const FileInfo& info) const override {
            return archive.prepare(options, info);
        }
        BackupResult save(const BackupOptions& options, const std::vector<ScannedEntry>& entries,
                          ProgressReporter& progress, const CancelToken& cancel) const override {
            if (entries.front().entry.path == "hold") {
                waiting = true;
                for (int i = 0; i < 500; ++i) {
                    cancel.check();
                    Sleep(10);
                }
            }
            return archive.save(options, entries, progress, cancel);
        }
    };
    TaskCoordinator tasks;
    ArchiveFactory factory;
    auto storage = std::make_shared<ControlledStorage>(factory);
    BackupService backups(tasks, storage);
    ExecutionLog log(root);
    BackupScheduler host(root, backups, log);
    ScheduleConfig c;
    c.realtime = true;
    c.name = "hold";
    c.sourceRoot = root + "/hold";
    c.archiveDir = root + "/out";
    c.intervalSeconds = 1;
    put(c.sourceRoot, "cancel");
    fs.createDirectory(c.archiveDir);
    auto first = host.addSchedule(c, 0);
    c.name = "recover";
    c.sourceRoot = root + "/folder";
    c.encrypted = true;
    fs.createDirectory(c.sourceRoot);
    auto second = host.addSchedule(c, 1, "rt-key");
    fs.remove(c.sourceRoot);
    host.start();
    for (int i = 0; i < 300 && !storage->waiting; ++i) Sleep(10);
    ASSERT_TRUE(storage->waiting);
    EXPECT_TRUE(host.listSchedules().configs.front().local);
    host.setEnabled(first, false, 2);
    host.cancel(first);
    fs.createDirectory(c.sourceRoot);
    put(c.sourceRoot + "/data", "restored");
    std::string saved;
    bool cancelled = false, missing = false;
    for (int i = 0; i < 200 && saved.empty(); ++i) {
        for (auto& r : log.history()) {
            if (r.taskId == first && r.code == ErrorCode::CANCELLED) cancelled = true;
            if (r.taskId == second && r.code != ErrorCode::OK) missing = true;
            if (r.taskId == second && r.code == ErrorCode::OK) saved = r.archive;
        }
        Sleep(50);
    }
    host.stop();
    EXPECT_TRUE(cancelled);
    EXPECT_TRUE(missing);
    ASSERT_FALSE(saved.empty());
    EXPECT_EQ(fs.enumerate(c.archiveDir).size(), 1u);
    EXPECT_EQ(get(root + "/schedules.ini").find("rt-key"), std::string::npos);
    ProgressReporter progress;
    CancelToken cancel;
    RestoreService(factory).restore({saved, root + "/dest", MetadataMode::NONE, "rt-key"}, progress, cancel);
    EXPECT_EQ(get(root + "/dest/folder/data"), "restored");
}

} // namespace bm::test
