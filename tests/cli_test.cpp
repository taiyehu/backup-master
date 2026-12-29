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
    auto run = [&](QStringList args, int expected) {
        QProcess process;
        process.start(QString::fromStdWString(cli.wstring()), args);
        if (args.contains("--password-stdin")) {
            process.write("secret-123\n");
            process.closeWriteChannel();
        }
        ASSERT_TRUE(process.waitForFinished(10000));
        auto errors = process.readAllStandardError();
        EXPECT_FALSE(errors.contains("secret-123"));
        EXPECT_EQ(process.exitCode(), expected) << errors.constData();
        if (!expected) {
            EXPECT_TRUE(errors.contains("100%"));
            EXPECT_TRUE(process.readAllStandardOutput().contains("成功"));
        } else {
            EXPECT_FALSE(errors.isEmpty());
        }
    };
    run({"backup"}, 2);
    run({"restore", "--archive", archive, "--dest", base + "/out"}, 1);
    run({"backup", "--source", base + "/数据", "--archive", archive}, 0);
    run({"backup", "--source", base + "/数据", "--archive", archive, "--overwrite", "fail"}, 1);
    run({"restore", "--archive", archive, "--dest", base + "/out"}, 0);
    EXPECT_EQ(get(root + "/out/a"), get(src + "/a"));
    EXPECT_EQ(fs.enumerate(root + "/out"), fs.enumerate(src));
    run({"backup", "--source", base + "/数据", "--archive", archive, "--overwrite", "replace",
         "--name", "a", "--compress", "rle", "--password-stdin"}, 0);
    run({"restore", "--archive", archive, "--dest", base + "/private", "--password-stdin",
         "--metadata", "none"}, 0);
    EXPECT_EQ(fs.enumerate(root + "/private"), std::vector<std::string>{"a"});
    EXPECT_EQ(get(root + "/private/a"), get(src + "/a"));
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
        EXPECT_TRUE(process.waitForFinished(10000));
        EXPECT_EQ(process.exitCode(), expected) << process.readAllStandardError().constData();
        return QString::fromUtf8(process.readAllStandardOutput());
    };
    auto output = run({"schedule", "add", "--task-name", "日常", "--source", base + "/src",
                       "--archive-dir", base + "/out", "--interval", "60", "--encrypted"});
    auto id = output.left(36);
    ASSERT_EQ(id.size(), 36);
    EXPECT_TRUE(run({"schedule", "list"}).contains(id));
    run({"schedule", "remove", "--id", id, "--revision", "0"}, 1);
    run({"schedule", "remove", "--id", id, "--revision", "1"});
    EXPECT_FALSE(run({"schedule", "list"}).contains(id));
    run({"schedule", "log"});
    run({"schedule", "add", "--password", "forbidden"}, 2);
}

} // namespace bm::test
