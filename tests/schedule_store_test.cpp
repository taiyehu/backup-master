#include "file_fixture.h"
#include "core/automation/schedule_store.h"

namespace bm::test {
TEST_F(FileFixture, OptionalExcludedNamesRoundTrip) {
    ScheduleStore store(root);
    ScheduleConfig old;
    old.name = old.namePrefix = "旧任务";
    old.taskId = newTaskId();
    old.intervalSeconds = 60;
    auto timed = old;
    timed.taskId = newTaskId();
    timed.name = timed.namePrefix = "定时";
    auto before = serializeConfig(timed);
    timed.filter.excludedNames = {"*.tmp", "草稿 ?"};
    auto rt = timed;
    rt.taskId = newTaskId();
    rt.name = rt.namePrefix = "实时";
    rt.realtime = true;
    EXPECT_EQ(serializeConfig(timed).find(before + " 0 exclude-name "), 0u);
    EXPECT_EQ(serializeConfig(old).find("exclude-name"), std::string::npos);
    ASSERT_EQ(store.save({old, timed, rt}, 0), 1u);
    auto saved = store.load().configs;
    ASSERT_EQ(saved.size(), 3u);
    EXPECT_TRUE(saved[0].filter.excludedNames.empty());
    EXPECT_FALSE(saved[1].realtime);
    EXPECT_TRUE(saved[2].realtime);
    for (auto i : {1, 2}) EXPECT_EQ(saved[i].filter.excludedNames, timed.filter.excludedNames);
    auto path = root + "/schedules.ini";
    auto text = get(path);
    text.replace(text.find("exclude-name 2"), 14, "exclude-name 3");
    put(path, text);
    EXPECT_THROW(store.load(), Error);
}

TEST_F(FileFixture, ScheduleRevisionAndAtomicSave) {
    ScheduleStore store(root), second(root);
    fs.createDirectory(root + "/src");
    fs.createDirectory(root + "/out");
    ScheduleConfig config;
    config.sourceRoot = root + "/src";
    config.archiveDir = root + "/out";
    config.name = "测试任务";
    config.namePrefix = "我的文件";
    config.taskId = newTaskId();
    config.encrypted = true;
    config.compression = CompressionAlgo::LZ77;
    config.filter.names = {"*.txt", "*.bin"};
    config.filter.types = {FilterFileType::REGULAR, FilterFileType::DIRECTORY};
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
    auto modern = get(path);
    put(path, modern.substr(0, modern.size() - 6) + "\n");
    auto legacy = second.load().configs.at(0);
    EXPECT_FALSE(legacy.singleFile);
    EXPECT_TRUE(legacy.credential.empty());
    put(path, modern);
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
TEST_F(FileFixture, PreserveUnsupportedTypesAndExpandLegacyLinks) {
    ScheduleStore store(root);
    ScheduleConfig c;
    c.taskId = newTaskId();
    c.name = c.namePrefix = "旧任务";
    c.intervalSeconds = 100;
    c.filter.types = {FilterFileType::PIPE};
    auto path = root + "/schedules.ini";
    put(path, "[schedules]\nrevision=1\ncount=1\ntask0=" + serializeConfig(c) + "\n");
    auto old = store.load().configs.at(0);
    EXPECT_FALSE(old.enabled);
    EXPECT_THROW(FilterEngine::validate(old.filter), Error);
    c.taskId = newTaskId();
    c.name = "另一个任务";
    c.filter.types = {FilterFileType::LEGACY_LINK};
    ASSERT_EQ(store.save({old, c}, 1), 2u);
    auto both = store.load().configs;
    EXPECT_EQ(both.at(0).filter.types, old.filter.types);
    EXPECT_TRUE(both.at(1).enabled);
    EXPECT_EQ(both.at(1).filter.types, (std::vector<FilterFileType>{FilterFileType::SYMLINK, FilterFileType::JUNCTION}));
}

TEST_F(FileFixture, ScheduleNamesAndLegacyMigration) {
    ScheduleStore store(root);
    ScheduleConfig task;
    task.taskId = newTaskId();
    task.intervalSeconds = 60;
    task.sourceRoot = root + "/source";
    task.archiveDir = root;
    put(task.sourceRoot, "test");
    for (auto name : {"  ", "a/b", "a\\b", "a:b", "con.txt", "LPT1", "bad.", "测试 \"任务\""}) {
        task.name = name;
        EXPECT_THROW(validateConfig(task), Error) << name;
    }
    task.name = std::string(101, 'x');
    EXPECT_THROW(validateConfig(task), Error);
    task.name = std::string(100, 'x');
    EXPECT_NO_THROW(validateConfig(task));
    task.name = "  Backup  ";
    validateConfig(task);
    EXPECT_EQ(task.name, "Backup");
    auto duplicate = task;
    duplicate.taskId = newTaskId();
    duplicate.name = "backup";
    EXPECT_THROW(store.save({task, duplicate}, 0), Error);
    auto invalid = task;
    invalid.taskId = newTaskId();
    invalid.name = "CON";
    put(root + "/schedules.ini", "[schedules]\nrevision=8\ncount=3\ntask0=" + serializeConfig(task) +
        "\ntask1=" + serializeConfig(duplicate) + "\ntask2=" + serializeConfig(invalid) + "\n");
    auto list = store.load();
    ASSERT_EQ(list.configs.size(), 3u);
    EXPECT_EQ(list.configs[0].name, "Backup");
    EXPECT_EQ(list.configs[1].name, "迁移任务-1");
    EXPECT_EQ(list.configs[2].name, "迁移任务-2");
    EXPECT_EQ(list.configs[2].taskId, invalid.taskId);
    EXPECT_EQ(store.save(list.configs, 8), 9u);
    EXPECT_EQ(store.load().configs.at(1).name, "迁移任务-1");
}
} // namespace bm::test
