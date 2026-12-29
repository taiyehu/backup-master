#include "file_fixture.h"
#include "core/automation/retention_manager.h"

namespace bm::test {

TEST_F(FileFixture, RetentionIdentitiesAndCount) {
    ExecutionLog log(root);
    RetentionManager manager(log);
    ScheduleConfig c;
    c.archiveDir = root;
    c.taskId = newTaskId();
    c.namePrefix = "old";
    auto create = [&](int time, bool recorded = true) {
        auto path = fs.absolutePath(archiveName(c, time));
        put(path, "archive");
        ExecutionRecord record{time, c.taskId, ErrorCode::OK, "成功", path, fs.fileInfo(path).id};
        if (recorded) log.append(record);
        return record;
    };
    auto replaced = create(1700000000);
    std::filesystem::rename(std::filesystem::u8path(replaced.archive), std::filesystem::u8path(root + "/moved"));
    put(replaced.archive, "foreign");
    auto busy = create(1700000001);
    auto lock = fs.openRead(busy.archive);
    auto old = create(1700000002);
    auto foreign = create(1700000003, false);
    c.namePrefix = "updated";
    auto latest = create(1700200000);
    auto report = manager.prune(root, c.taskId, {1, 0}, latest);
    EXPECT_EQ(report.deleted.size(), 1u);
    EXPECT_EQ(report.failures.size(), 1u);
    EXPECT_EQ(report.skipped.size(), 1u);
    EXPECT_EQ(get(replaced.archive), "foreign");
    EXPECT_TRUE(fs.exists(foreign.archive));
    EXPECT_TRUE(fs.exists(latest.archive));
    EXPECT_FALSE(fs.exists(old.archive));
    lock.reset();
    EXPECT_EQ(manager.prune(root, c.taskId, {0, 1}, latest).deleted.size(), 1u);
    EXPECT_FALSE(fs.exists(busy.archive));
}

} // namespace bm::test
