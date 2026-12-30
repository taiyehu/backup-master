#include "file_fixture.h"
#include "core/automation/backup_scheduler.h"
#include <QProcess>
#include "core/automation/user_lock.h"

namespace bm::test {

static void runChild(const QString& path) {
    auto root = path.toStdString();
    TaskCoordinator tasks;
    ArchiveFactory factory;
    BackupService backups(tasks, factory);
    ExecutionLog log(root);
    BackupScheduler scheduler(root, backups, log);
    try {
        scheduler.start();
        FAIL() << "second scheduler acquired lock";
    } catch (const Error& error) {
        EXPECT_EQ(error.code(), ErrorCode::BUSY);
    }
    auto first = scheduler.listSchedules();
    ASSERT_EQ(first.configs.size(), 1u);
    auto config = first.configs.front();
    EXPECT_TRUE(config.running);
    EXPECT_FALSE(config.local);
    try {
        scheduler.execute(config.taskId);
        FAIL() << "duplicate task acquired lock";
    } catch (const Error& error) {
        EXPECT_EQ(error.code(), ErrorCode::BUSY);
    }
    EXPECT_THROW(scheduler.removeSchedule(config.taskId, first.revision), Error);
    std::cout << "checked" << std::endl;
    std::string release;
    std::getline(std::cin, release);
    config.intervalSeconds = 1;
    config.enabled = true;
    scheduler.updateSchedule(config, first.revision);
    EXPECT_THROW(scheduler.removeSchedule(config.taskId, first.revision), Error);
}

TEST_F(FileFixture, SchedulerCrossProcessReload) {
    auto path = qEnvironmentVariable("BM_TEST_SCHEDULE_ROOT");
    if (!path.isEmpty()) return runChild(path);
    TaskCoordinator tasks;
    ArchiveFactory factory;
    BackupService backups(tasks, factory);
    ExecutionLog log(root);
    BackupScheduler scheduler(root, backups, log);
    ScheduleConfig c;
    c.name = "跨进程";
    c.sourceRoot = root + "/src";
    c.archiveDir = root + "/out";
    c.namePrefix = "archive";
    c.intervalSeconds = 60;
    c.enabled = false;
    fs.createDirectory(c.sourceRoot);
    fs.createDirectory(c.archiveDir);
    put(c.sourceRoot + "/data", "first");
    auto id = scheduler.addSchedule(c, 0);
    scheduler.start();
    wchar_t exe[32768]{};
    ASSERT_TRUE(GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe))));
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("BM_TEST_SCHEDULE_ROOT", QString::fromStdString(root));
    process.setProcessEnvironment(environment);
    {
        auto name = L"task-" + std::wstring(id.begin(), id.end());
        UserLock taskLock(name.c_str(), 0);
        process.start(QString::fromWCharArray(exe), {"--gtest_filter=FileFixture.SchedulerCrossProcessReload"});
        QByteArray output;
        while (!output.contains("checked") && process.waitForReadyRead(5000)) output += process.readAllStandardOutput();
        ASSERT_TRUE(output.contains("checked")) << output.constData();
    }
    process.write("continue\n");
    ASSERT_TRUE(process.waitForFinished(10000));
    ASSERT_EQ(process.exitCode(), 0) << process.readAllStandardOutput().constData();
    EXPECT_THROW(scheduler.removeSchedule(id, 1), Error);
    for (int i = 0; i < 120 && log.queryRecent().empty(); ++i) Sleep(50);
    scheduler.stop();
    ASSERT_FALSE(log.queryRecent().empty());
    EXPECT_EQ(log.queryRecent().front().taskId, id);
    EXPECT_EQ(scheduler.listSchedules().revision, 2u);
}

} // namespace bm::test
