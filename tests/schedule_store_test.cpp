#include "file_fixture.h"
#include "core/automation/schedule_store.h"

namespace bm::test {
TEST_F(FileFixture, ScheduleRevisionAndAtomicSave) {
    ScheduleStore store(root), second(root);
    fs.createDirectory(root + "/src");
    fs.createDirectory(root + "/out");
    ScheduleConfig config;
    config.sourceRoot = root + "/src";
    config.archiveDir = root + "/out";
    config.name = "测试 \"任务\"";
    config.namePrefix = "我的文件";
    config.taskId = newTaskId();
    config.encrypted = true;
    config.compression = CompressionAlgo::LZ77;
    config.filter.names = {"*.txt", "*.bin"};
    config.filter.types = {EntryType::REGULAR, EntryType::DIRECTORY};
    config.filter.minSize = 0;
    config.retention.maxCount = 3;
    ASSERT_NE(config.taskId, newTaskId());
    EXPECT_EQ(config.taskId.size(), 36u);
    EXPECT_THROW(validateConfig(config), Error);
    config.intervalSeconds = 3600;
    validateConfig(config);
    EXPECT_EQ(store.save({config}, 0), 1u);
    EXPECT_THROW(second.save({}, 0), Error);
    auto loaded = second.load();
    ASSERT_EQ(loaded.configs.size(), 1u);
    EXPECT_EQ(serializeConfig(loaded.configs[0]), serializeConfig(config));
    auto path = root + "/schedules.ini";
    auto lock = fs.openRead(path);
    auto original = get(path);
    EXPECT_THROW(store.save({}, 1), Error);
    EXPECT_EQ(get(path), original);
    lock.reset();
    EXPECT_EQ(second.save({}, 1), 2u);
    EXPECT_TRUE(store.load().configs.empty());
    put(path, original.substr(0, original.size() - 2));
    EXPECT_THROW(store.load(), Error);
    EXPECT_THROW(store.save({}, 2), Error);
}
} // namespace bm::test
