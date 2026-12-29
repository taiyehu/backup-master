#include "file_fixture.h"
#include "core/automation/backup_scheduler.h"
#include <chrono>

namespace bm::test {

TEST(Scheduler, NoCatchUp) {
    ScheduleConfig c;
    c.firstRun = 100;
    c.intervalSeconds = 10;
    EXPECT_EQ(BackupScheduler::calculateNextRun(c, 99), 100);
    EXPECT_EQ(BackupScheduler::calculateNextRun(c, 100), 110);
    EXPECT_EQ(BackupScheduler::calculateNextRun(c, 6005), 6010);
    c.enabled = false;
    EXPECT_EQ(BackupScheduler::calculateNextRun(c, 10), 0);
}

TEST_F(FileFixture, SchedulerBusySecretStop) {
    TaskCoordinator coordinator;
    ArchiveFactory factory;
    BackupService backups(coordinator, factory);
    ExecutionLog log(root);
    BackupScheduler scheduler(root, backups, log);
    ScheduleConfig c;
    c.name = "周期任务";
    c.namePrefix = "test";
    c.sourceRoot = root + "/src";
    c.archiveDir = root + "/output";
    c.intervalSeconds = 1;
    c.encrypted = true;
    fs.createDirectory(c.sourceRoot);
    fs.createDirectory(c.archiveDir);
    put(c.sourceRoot + "/a", "data");
    auto id = scheduler.addSchedule(c, 0);
    scheduler.start();
    scheduler.start();
    auto waitCode = [&](ErrorCode code) {
        for (int i = 0; i < 120; ++i) {
            auto recent = log.queryRecent();
            if (!recent.empty() && recent.front().code == code) return true;
            Sleep(50);
        }
        return false;
    };
    ASSERT_TRUE(waitCode(ErrorCode::PASSWORD));
    {
        detail::BackupSlot lock(coordinator);
        scheduler.setSessionSecret(id, "memory-only");
        ASSERT_TRUE(waitCode(ErrorCode::BUSY));
    }
    ASSERT_TRUE(waitCode(ErrorCode::OK));
    scheduler.stop();
    EXPECT_FALSE(fs.enumerate(c.archiveDir).empty());
    EXPECT_EQ(get(root + "/schedules.ini").find("memory-only"), std::string::npos);
    scheduler.start();
    EXPECT_TRUE(waitCode(ErrorCode::PASSWORD));
    scheduler.stop();
    scheduler.removeSchedule(id, 1);
    EXPECT_TRUE(scheduler.listSchedules().configs.empty());
    EXPECT_FALSE(fs.enumerate(c.archiveDir).empty());
}

} // namespace bm::test
