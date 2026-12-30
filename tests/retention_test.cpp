#include "file_fixture.h"
#include "core/automation/retention_manager.h"

namespace bm::test {

TEST_F(FileFixture, RetentionIdentitiesAndCount) {
    ExecutionLog log(root);
    RetentionManager manager(log);
    ScheduleConfig c;
    c.archiveDir = root;
    c.taskId = newTaskId();
    c.name = "old";
    auto create = [&](int time, bool recorded = true) {
        auto path = fs.absolutePath(archiveName(c, time));
        if (time == 1700000002) path.insert(path.find("old-") + 4, c.taskId + "-");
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
    c.name = "updated";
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

TEST_F(FileFixture, RetentionNameReuseAndRename) {
    ExecutionLog log(root);
    RetentionManager manager(log);
    ScheduleConfig c;
    c.name = "课程资料";
    c.namePrefix = "实时";
    c.archiveDir = root;
    auto make = [&](int now) {
        auto path = fs.absolutePath(archiveName(c, now));
        put(path, "archive");
        ExecutionRecord r{now, c.taskId, ErrorCode::OK, "成功", path, fs.fileInfo(path).id};
        log.append(r);
        return r;
    };
    EXPECT_NE(archiveName(c, 1700000000).find("/实时-"), std::string::npos);
    c.taskId = newTaskId();
    auto original = make(1700000000);
    EXPECT_EQ(original.archive.find(c.taskId), std::string::npos);
    auto leaf = std::filesystem::u8path(original.archive).filename().u8string();
    EXPECT_EQ(leaf.find("课程资料-"), 0u);
    EXPECT_EQ(leaf.size(), std::string("课程资料-20261230-143157.bkm").size());
    c.taskId = newTaskId();
    auto first = make(1700000001);
    c.name = "改名";
    auto current = make(1700000002);
    EXPECT_EQ(manager.prune(root, c.taskId, {1, 0}, current).deleted.size(), 1u);
    EXPECT_TRUE(fs.exists(original.archive));
    EXPECT_FALSE(fs.exists(first.archive));
    EXPECT_TRUE(fs.exists(current.archive));
}
} // namespace bm::test
