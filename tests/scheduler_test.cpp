#include "file_fixture.h"
#include "core/automation/backup_scheduler.h"
#include <chrono>
#include "core/operations/restore/restore_service.h"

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
    put(c.sourceRoot + "/a:Zone.Identifier", "zone");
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
        scheduler.setEnabled(id, true, 2);
        ASSERT_TRUE(waitCode(ErrorCode::BUSY));
    }
    ASSERT_TRUE(waitCode(ErrorCode::OK));
    scheduler.stop();
    EXPECT_NE(log.queryRecent().front().message.find("ADS"), std::string::npos);
    EXPECT_FALSE(fs.enumerate(c.archiveDir).empty());
    ProgressReporter progress;
    CancelToken cancel;
    auto dest = root + "/dest";
    RestoreService(factory).restore({log.queryRecent().front().archive, dest, MetadataMode::NONE, "memory-only"},
                                    progress, cancel);
    EXPECT_EQ(get(dest + "/src/a"), "data");
    EXPECT_EQ(get(root + "/schedules.ini").find("memory-only"), std::string::npos);
    scheduler.start();
    EXPECT_TRUE(waitCode(ErrorCode::PASSWORD));
    scheduler.stop();
    scheduler.removeSchedule(id, 4);
    EXPECT_TRUE(scheduler.listSchedules().configs.empty());
    EXPECT_FALSE(fs.enumerate(c.archiveDir).empty());
}

TEST_F(FileFixture, ScheduleFileCredentialLifecycle) {
    TaskCoordinator coordinator;
    ArchiveFactory factory;
    BackupService backups(coordinator, factory);
    ExecutionLog log(root);
    BackupScheduler scheduler(root, backups, log);
    ScheduleConfig config;
    config.sourceRoot = root + "/file";
    config.archiveDir = root;
    config.name = config.namePrefix = "one";
    config.encrypted = true;
    config.enabled = false;
    config.intervalSeconds = 90;
    put(config.sourceRoot, "actual-data");
    auto id = scheduler.addSchedule(config, 0, "first-key");
    auto saved = scheduler.listSchedules().configs.at(0);
    ASSERT_TRUE(saved.singleFile);
    EXPECT_FALSE(saved.credentialError);
    EXPECT_EQ(get(root + "/schedules.ini").find("first-key"), std::string::npos);
    auto key = root + "/" + id + "-" + saved.credential + ".dpapi";
    EXPECT_EQ(get(key).find("first-key"), std::string::npos);
    auto guard = fs.openRead(root + "/schedules.ini");
    EXPECT_THROW(scheduler.updateSchedule(saved, 1, "not-saved"), Error);
    guard.reset();
    scheduler.execute(id);
    EXPECT_FALSE(scheduler.listSchedules().configs.at(0).enabled);
    auto record = log.history().at(0);
    EXPECT_TRUE(record.immediate);
    EXPECT_GE(record.time, record.started);
    ProgressReporter progress;
    CancelToken cancel;
    RestoreService(factory).restore({record.archive, root + "/dest", MetadataMode::NONE, "first-key"}, progress, cancel);
    EXPECT_EQ(get(root + "/dest/file"), "actual-data");
    scheduler.updateSchedule(saved, 1, "next-key");
    EXPECT_FALSE(fs.exists(key));
    saved = scheduler.listSchedules().configs.at(0);
    scheduler.setEnabled(id, true, 2);
    auto next = scheduler.listSchedules().configs.at(0).nextRunTime;
    scheduler.execute(id);
    EXPECT_EQ(scheduler.listSchedules().configs.at(0).nextRunTime, next);
    fs.remove(config.sourceRoot);
    fs.createDirectory(config.sourceRoot);
    EXPECT_THROW(scheduler.execute(id), Error);
    EXPECT_EQ(log.queryRecent().front().code, ErrorCode::CONFLICT);
    key = root + "/" + id + "-" + saved.credential + ".dpapi";
    fs.remove(key);
    put(key, "broken");
    EXPECT_TRUE(scheduler.listSchedules().configs.at(0).credentialError);
    EXPECT_THROW(scheduler.execute(id), Error);
    EXPECT_FALSE(scheduler.listSchedules().configs.at(0).enabled);
    scheduler.removeSchedule(id, 4);
    EXPECT_FALSE(fs.exists(key));
}

TEST_F(FileFixture, ScheduleRunningCancellationAndStop) {
    TaskCoordinator coordinator;
    ArchiveFactory factory;
    BackupService backups(coordinator, factory);
    ExecutionLog log(root);
    BackupScheduler scheduler(root, backups, log);
    ScheduleConfig config;
    config.sourceRoot = root + "/single";
    config.archiveDir = root + "/out";
    fs.createDirectory(config.archiveDir);
    config.name = config.namePrefix = "cancel";
    config.intervalSeconds = 3600;
    config.compression = CompressionAlgo::HUFFMAN;
    put(config.sourceRoot, std::string(16 * 1024 * 1024, 'c'));
    auto id = scheduler.addSchedule(config, 0);
    for (int round = 0; round < 2; ++round) {
        auto task = std::async(std::launch::async, [&] {
            try { scheduler.execute(id); }
            catch (const Error& e) { return e.code(); }
            return ErrorCode::OK;
        });
        ScheduleConfig active;
        for (int i = 0; i < 400; ++i) {
            active = scheduler.listSchedules().configs.at(0);
            if (active.running && active.local) break;
            Sleep(5);
        }
        ASSERT_TRUE(active.running && active.local);
        EXPECT_THROW(scheduler.removeSchedule(id, 1), Error);
        EXPECT_THROW(scheduler.updateSchedule(active, 1), Error);
        EXPECT_THROW(scheduler.execute(id), Error);
        EXPECT_THROW(scheduler.cancel("wrong-id"), Error);
        if (round) scheduler.setEnabled(id, false, 1);
        scheduler.cancel(id);
        EXPECT_EQ(task.get(), ErrorCode::CANCELLED);
        auto after = scheduler.listSchedules().configs.at(0);
        EXPECT_FALSE(after.running);
        EXPECT_EQ(after.enabled, !round);
        EXPECT_TRUE(fs.enumerate(config.archiveDir).empty());
        EXPECT_EQ(log.queryRecent().front().code, ErrorCode::CANCELLED);
    }
}

} // namespace bm::test
