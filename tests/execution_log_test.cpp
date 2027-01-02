#include "file_fixture.h"
#include "core/automation/execution_log.h"
#include <thread>

namespace bm::test {
TEST_F(FileFixture, ExecutionLogRoundTripAndLimit) {
    ExecutionLog log(root);
    auto append = [&] {
        for (int i = 0; i < 51; ++i) {
            log.append({100, "job", ErrorCode::BUSY, "跳过本次", {}, {}});
        }
    };
    std::thread worker(append);
    append();
    worker.join();
    log.append({101, "job", ErrorCode::OK, "成功", "C:/中文 路径", {123, 456}});
    auto last = ExecutionLog(root).queryRecent();
    ASSERT_EQ(last.size(), 100u);
    EXPECT_EQ(last.front().identity, FileId(123, 456));
    EXPECT_EQ(last.front().archive, "C:/中文 路径");
    EXPECT_EQ(last[1].code, ErrorCode::BUSY);
    EXPECT_EQ(log.history().size(), 103u);
}

TEST_F(FileFixture, ExcludedNamesChangeRealtimeBaseline) {
    TaskCoordinator tasks;
    ArchiveFactory factory;
    BackupService backups(tasks, factory);
    ProgressReporter progress;
    ScheduleConfig c;
    c.archiveDir = root;
    c.sourceRoot = root + "/src";
    c.name = "watch";
    c.taskId = newTaskId();
    c.realtime = true;
    fs.createDirectory(c.sourceRoot);
    put(c.sourceRoot + "/keep", "data");
    auto saved = runAutomatic(c, {}, backups, progress);
    ASSERT_EQ(saved.code, ErrorCode::OK);
    ASSERT_FALSE(saved.baseline.empty());
    auto same = runAutomatic(c, {}, backups, progress, nullptr, &saved);
    ASSERT_TRUE(same.unchanged);
    c.filter.excludedNames = {"*.tmp"};
    auto updated = runAutomatic(c, {}, backups, progress, nullptr, &saved);
    ASSERT_EQ(updated.code, ErrorCode::OK);
    EXPECT_FALSE(updated.unchanged);
    EXPECT_NE(updated.baseline, saved.baseline);
    EXPECT_TRUE(fs.exists(updated.archive));
}

TEST_F(FileFixture, AutomaticIdentityAndSecret) {
    fs.createDirectory(root + "/src");
    put(root + "/src/data", "sample");
    TaskCoordinator tasks;
    ArchiveFactory factory;
    BackupService backups(tasks, factory);
    ScheduleConfig c;
    c.archiveDir = root;
    c.sourceRoot = root + "/src";
    c.name = "daily";
    c.taskId = newTaskId();
    c.encrypted = true;
    ProgressReporter progress;
    ExecutionLog log(root);
    auto missing = runAutomatic(c, {}, backups, progress);
    EXPECT_EQ(missing.code, ErrorCode::PASSWORD);
    log.append(missing);
    auto saved = runAutomatic(c, "not-for-log", backups, progress);
    ASSERT_EQ(saved.code, ErrorCode::OK);
    EXPECT_EQ(saved.identity, fs.fileInfo(saved.archive).id);
    log.append(saved);
    EXPECT_EQ(get(root + "/executions.log").find("not-for-log"), std::string::npos);
}
} // namespace bm::test
