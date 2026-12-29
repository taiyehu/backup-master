#include "file_fixture.h"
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

} // namespace bm::test
