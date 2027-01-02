#include "file_fixture.h"
#include <backup/core.h>
#include <QProcess>
#include <atomic>

namespace bm::test {

TEST_F(FileFixture, AutomaticApiLifecycle) {
    // 即使整个 GoogleTest 程序一次运行，子进程也会在第一次调用 DLL 前隔离配置。
    if (!qEnvironmentVariableIsSet("BM_API_TEST_CHILD")) {
        wchar_t exe[32768]{};
        ASSERT_TRUE(GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe))));
        QProcess child;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("BM_API_TEST_CHILD", "1");
        env.insert("LOCALAPPDATA", QString::fromStdString(root));
        child.setProcessEnvironment(env);
        child.start(QString::fromWCharArray(exe), {"--gtest_filter=FileFixture.AutomaticApiLifecycle"});
        ASSERT_TRUE(child.waitForFinished(20000));
        ASSERT_EQ(child.exitCode(), 0) << child.readAllStandardOutput().constData();
        return;
    }
    wchar_t previous[32768]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", previous, DWORD(std::size(previous)));
    struct Observer {
        std::atomic<int> calls{};
        std::atomic<int> stopCode{BM_OK};
        std::atomic<uint64_t> id{};
    } observer;
    struct Cleanup {
        const wchar_t* previous;
        uint64_t session{};
        ~Cleanup() {
            if (session) bm_realtime_stop(session, nullptr);
            bm_scheduler_stop(nullptr);
            SetEnvironmentVariableW(L"LOCALAPPDATA", previous);
        }
    } cleanup{n ? previous : nullptr};
    auto src = root + "/src", out = root + "/out";
    fs.createDirectory(src);
    fs.createDirectory(out);
    ASSERT_TRUE(SetEnvironmentVariableW(L"LOCALAPPDATA", nullptr));
    bm_schedule_list_result* unavailable{};
    EXPECT_EQ(bm_schedule_list(&unavailable, nullptr), BM_ERR_IO);
    auto archive = root + "/manual.bkm";
    put(src + "/data", "manual");
    bm_backup_options manual{sizeof(manual), src.c_str(), archive.c_str()};
    bm_backup_result saved{sizeof(saved)};
    ASSERT_EQ(bm_backup_execute(&manual, &saved, nullptr, nullptr, nullptr, nullptr), BM_OK);
    bm_free(saved.archive_path);
    ASSERT_TRUE(SetEnvironmentVariableW(L"LOCALAPPDATA", std::filesystem::u8path(root).c_str()));
    bm_schedule_config config{};
    config.struct_size = sizeof(config);
    config.name = "任务";
    config.source_root = src.c_str();
    config.archive_dir = out.c_str();
    config.prefix = nullptr;
    config.interval_seconds = 3600;
    config.encrypted = 1;
    config.password = "secret";
    bm_filter filter{"name", "*.txt"};
    config.filters = &filter;
    config.filter_count = 1;
    bm_error error{};
    char id[37]{};
    uint64_t revision{};
    auto single = src + "/data";
    config.source_root = single.c_str();
    EXPECT_NE(bm_schedule_create(&config, 0, id, &revision, &error), BM_OK);
    config.prefix = "test";
    EXPECT_NE(bm_realtime_start(&config, "secret", nullptr, nullptr, &cleanup.session, &error), BM_OK);
    config.source_root = src.c_str();
    config.prefix = nullptr;
    config.password = nullptr;
    filter = {"type", "device"};
    EXPECT_EQ(bm_schedule_create(&config, 0, id, &revision, &error), BM_ERR_UNSUPPORTED);
    EXPECT_EQ(bm_realtime_task_create(&config, 0, id, &revision, &error), BM_ERR_UNSUPPORTED);
    bm_filter rules[]{{"name", "*.txt"}, {"exclude-name", "draft*"}};
    config.filters = rules;
    config.filter_count = 2;
    EXPECT_EQ(bm_schedule_create(&config, 0, id, &revision, &error), BM_ERR_PASSWORD);
    config.struct_size = offsetof(bm_schedule_config, password);
    ASSERT_EQ(bm_schedule_create(&config, 0, id, &revision, &error), BM_OK) << error.message;
    ASSERT_EQ(bm_scheduler_start(&error), BM_OK);
    ASSERT_EQ(bm_schedule_set_secret(id, "secret", &error), BM_OK);
    bm_schedule_list_result* list{};
    ASSERT_EQ(bm_schedule_list(&list, &error), BM_OK);
    ASSERT_EQ(list->count, 1u);
    EXPECT_STREQ(list->items[0].task_id, id);
    ASSERT_EQ(list->items[0].filter_count, 2u);
    EXPECT_STREQ(list->items[0].filters[0].value, "*.txt");
    EXPECT_STREQ(list->items[0].filters[1].key, "exclude-name");
    EXPECT_STREQ(list->items[0].filters[1].value, "draft*");
    EXPECT_EQ(bm_schedule_update(list->items, revision, &revision, &error), BM_OK);
    bm_free(list);
    EXPECT_EQ(bm_schedule_remove(id, 1, &revision, &error), BM_ERR_CONFLICT);
    ASSERT_EQ(bm_schedule_remove(id, revision, &revision, &error), BM_OK);
    ASSERT_EQ(bm_scheduler_stop(&error), BM_OK);
    config.struct_size = sizeof(config);
    config.prefix = "test";
    config.encrypted = 0;
    auto callback = [](const bm_progress*, void* data) {
        auto& state = *static_cast<Observer*>(data);
        if (!state.calls++) state.stopCode = bm_realtime_stop(state.id, nullptr);
    };
    ASSERT_EQ(bm_realtime_start(&config, nullptr, callback, &observer, &cleanup.session, &error), BM_OK);
    observer.id = cleanup.session;
    put(src + "/draft1.txt", "excluded");
    put(src + "/test.txt", "data");
    put(src + "/test.txt:Zone.Identifier", "zone");
    for (int i = 0; i < 100 && fs.enumerate(out).empty(); ++i) Sleep(50);
    EXPECT_EQ(bm_realtime_stop(cleanup.session, &error), BM_OK);
    cleanup.session = 0;
    bm_execution_list* logs{};
    ASSERT_EQ(bm_execution_log_recent(10, &logs, &error), BM_OK);
    ASSERT_EQ(logs->count, 1u);
    EXPECT_EQ(logs->items[0].code, BM_OK);
    EXPECT_TRUE(fs.exists(logs->items[0].archive));
    EXPECT_NE(std::string(logs->items[0].message).find("ADS"), std::string::npos);
    auto dest = root + "/restored";
    bm_restore_options request{sizeof(request), logs->items[0].archive, dest.c_str()};
    bm_restore_result result{sizeof(result)};
    EXPECT_EQ(bm_restore_execute(&request, &result, nullptr, nullptr, nullptr, &error), BM_OK);
    bm_free(result.actual_path);
    bm_free(result.warnings);
    bm_free(result.rollback);
    bm_free(logs);
    EXPECT_EQ(get(dest + "/src/test.txt"), "data");
    EXPECT_FALSE(fs.exists(dest + "/src/data"));
    EXPECT_FALSE(fs.exists(dest + "/src/draft1.txt"));
    EXPECT_EQ(observer.stopCode.load(), BM_ERR_BUSY);
    auto calls = observer.calls.load();
    EXPECT_GT(calls, 0);
    for (int i = 0; i < 3; ++i) {
        ASSERT_EQ(bm_scheduler_start(&error), BM_OK);
        ASSERT_EQ(bm_realtime_start(&config, nullptr, callback, &observer, &cleanup.session, &error), BM_OK);
        ASSERT_EQ(bm_realtime_stop(cleanup.session, &error), BM_OK);
        cleanup.session = 0;
        put(src + "/test.txt", "after stop");
        ASSERT_EQ(bm_scheduler_stop(&error), BM_OK);
    }
    Sleep(600);
    EXPECT_EQ(observer.calls.load(), calls);
    EXPECT_EQ(fs.enumerate(out).size(), 1u);
}

} // namespace bm::test
