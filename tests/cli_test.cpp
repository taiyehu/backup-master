#include "file_fixture.h"
#include <QProcess>
#include <QCoreApplication>

namespace bm::test {

TEST_F(FileFixture, CliRoundTripAndExitCodes) {
    wchar_t exe[32768]{};
    ASSERT_TRUE(GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe))));
    auto cli = std::filesystem::path(exe).parent_path() / "backup-master.exe";
    auto src = root + "/数据";
    fs.createDirectory(src);
    fs.createDirectory(src + "/空");
    put(src + "/a", std::string("a\0b", 3));
    QString base = QString::fromStdString(root);
    QString archive = base + "/包.bkm";
    auto run = [&](QStringList args, int expected, const char* reason = nullptr, const char* password = "secret-123") {
        QProcess process;
        process.start(QString::fromStdWString(cli.wstring()), args);
        if (args.contains("--password-stdin")) {
            process.write(QByteArray(password) + "\n");
            process.closeWriteChannel();
        }
        ASSERT_TRUE(process.waitForFinished(10000));
        auto errors = process.readAllStandardError();
        EXPECT_FALSE(errors.contains("secret-123"));
        if (reason) {
            EXPECT_TRUE(errors.contains(reason)) << errors.constData();
            EXPECT_FALSE(errors.contains(password));
            EXPECT_FALSE(errors.contains("访问权限"));
        }
        EXPECT_EQ(process.exitCode(), expected) << errors.constData();
        if (!expected) {
            EXPECT_TRUE(errors.contains("100%"));
            auto output = process.readAllStandardOutput();
            EXPECT_TRUE(output.contains("成功"));
            if (args.first() == "restore") EXPECT_TRUE(output.contains(root.c_str()));
        } else {
            EXPECT_FALSE(errors.isEmpty());
        }
    };
    run({"backup"}, 2);
    run({"backup", "--source", base + "/数据", "--archive", archive, "--type", "pipe"}, 1, "不支持");
    put(src + "/a:Zone.Identifier", "zone");
    run({"backup", "--source", base + "/数据", "--archive", base + "/types.bkm", "--type", "file",
         "--owner", "@current"}, 0, "ADS");
    run({"backup", "--source", base + "/数据/a", "--archive", base + "/single.bkm"}, 0);
    run({"restore", "--archive", base + "/single.bkm", "--dest", base + "/out"}, 0);
    EXPECT_EQ(get(root + "/out/a"), get(src + "/a"));
    run({"restore", "--archive", archive, "--dest", base + "/out"}, 1);
    run({"backup", "--source", base + "/数据", "--archive", archive}, 0);
    run({"backup", "--source", base + "/数据", "--archive", archive, "--overwrite", "fail"}, 1);
    run({"restore", "--archive", archive, "--dest", base + "/out"}, 0);
    EXPECT_EQ(get(root + "/out/数据/a"), get(src + "/a"));
    EXPECT_EQ(fs.enumerate(root + "/out/数据"), fs.enumerate(src));
    run({"backup", "--source", base + "/数据", "--archive", archive, "--overwrite", "replace",
         "--name", "a", "--exclude-name", "skip*", "--compress", "rle", "--password-stdin"}, 0);
    run({"restore", "--archive", archive, "--dest", base + "/private"}, 1, "请输入密码");
    run({"restore", "--archive", archive, "--dest", base + "/private", "--password-stdin"},
        1, "密码错误", "wrong-secret");
    EXPECT_FALSE(fs.exists(root + "/private"));
    run({"restore", "--archive", archive, "--dest", base + "/private", "--password-stdin",
         "--metadata", "none"}, 0);
    EXPECT_EQ(fs.enumerate(root + "/private/数据"), std::vector<std::string>{"a"});
    EXPECT_EQ(get(root + "/private/数据/a"), get(src + "/a"));
#ifndef BM_DISABLE_VERIFY
    run({"verify", "--archive", archive, "--dest", base}, 2);
    run({"verify", "--archive", archive}, 1);
    run({"verify", "--archive", archive, "--password-stdin"}, 0);
    put(archive.toStdString(), "invalid");
    run({"verify", "--archive", archive}, 1);
#else
    run({"verify", "--archive", archive}, 2);
#endif
}

TEST_F(FileFixture, CliScheduleLifecycle) {
    wchar_t exe[32768]{};
    ASSERT_TRUE(GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe))));
    auto cli = std::filesystem::path(exe).parent_path() / "backup-master.exe";
    auto base = QString::fromStdString(root);
    fs.createDirectory(root + "/src");
    fs.createDirectory(root + "/out");
    auto run = [&](QStringList args, int expected = 0) {
        QProcess process;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("LOCALAPPDATA", base);
        process.setProcessEnvironment(env);
        process.start(QString::fromStdWString(cli.wstring()), args);
        if (args.contains("--password-stdin")) process.write("session-test-key\n");
        process.closeWriteChannel();
        EXPECT_TRUE(process.waitForFinished(10000));
        EXPECT_EQ(process.exitCode(), expected) << process.readAllStandardError().constData();
        return QString::fromUtf8(process.readAllStandardOutput());
    };
    put(root + "/src/data", "file-content");
    auto output = run({"schedule", "add", "--task-name", "日常", "--source", base + "/src/data",
                       "--archive-dir", base + "/out", "--interval", "60", "--encrypted", "--password-stdin"});
    auto id = output.left(36);
    ASSERT_EQ(id.size(), 36);
    run({"schedule", "add", "--task-name", " 日常 ", "--source", base + "/src/data",
         "--archive-dir", base + "/out", "--interval", "60"}, 1);
    run({"schedule", "add", "--prefix", "old"}, 2);
    EXPECT_TRUE(run({"schedule", "list"}).contains(id));
    run({"schedule", "remove", "--id", id, "--revision", "0"}, 1);
    run({"schedule", "stop", "--id", id});
    EXPECT_TRUE(run({"schedule", "list"}).contains("未启动"));
    run({"schedule", "update", "--id", id, "--source", base + "/src/data", "--task-name", "修改",
         "--archive-dir", base + "/out", "--interval", "120", "--max-count", "1"});
    EXPECT_TRUE(run({"schedule", "list"}).contains("未启动 加密"));
    run({"schedule", "execute", "--id", id});
    run({"schedule", "execute", "--id", id});
    auto history = run({"schedule", "log", "--id", id});
    EXPECT_EQ(history.count("备份成功"), 2);
    EXPECT_TRUE(history.contains("已淘汰"));
    EXPECT_FALSE(history.contains("自动 0 ->"));
    EXPECT_TRUE(run({"schedule", "list"}).contains("未启动"));
    run({"schedule", "start", "--id", id});
    EXPECT_TRUE(run({"schedule", "list"}).contains("已启动"));
    run({"schedule", "remove", "--id", id, "--revision", "4"});
    EXPECT_EQ(fs.enumerate(root + "/out").size(), 1u);
    EXPECT_FALSE(run({"schedule", "list"}).contains(id));
    run({"schedule", "log"});
    run({"schedule", "add", "--password", "forbidden"}, 2);
    auto rt = run({"realtime", "add", "--task-name", "实时", "--source", base + "/src/data",
                   "--archive-dir", base + "/out", "--disabled"}).left(36);
    ASSERT_EQ(rt.size(), 36);
    EXPECT_TRUE(run({"realtime", "list"}).contains("未启动"));
    EXPECT_FALSE(run({"schedule", "list"}).contains(rt));
    run({"schedule", "remove", "--id", rt}, 1);
    run({"realtime", "update", "--id", rt, "--task-name", "实时更新", "--source", base + "/src/data",
         "--archive-dir", base + "/out", "--interval", "42"});
    EXPECT_TRUE(run({"realtime", "list"}).contains("最小间隔 42 秒"));
    run({"realtime", "start", "--id", rt});
    run({"realtime", "execute", "--id", rt});
    EXPECT_TRUE(run({"realtime", "log", "--id", rt}).contains("备份成功"));
    run({"realtime", "stop", "--id", rt});
    run({"realtime", "remove", "--id", rt});
    for (QString command : {"schedule", "realtime"}) {
        auto key = run({command, "add", "--task-name", "排除", "--source", base + "/src",
                        "--archive-dir", base + "/out", "--interval", "60", "--disabled",
                        "--exclude-name", "DATA"}).left(36);
        ASSERT_EQ(key.size(), 36);
        run({command, "execute", "--id", key}, 1);
        EXPECT_TRUE(run({command, "log", "--id", key}).contains("没有符合条件"));
        run({command, "remove", "--id", key});
    }
}

} // namespace bm::test
