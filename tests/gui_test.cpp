#include "file_fixture.h"
#include "gui/main_window.h"
#include <QApplication>
#include <QProcess>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QElapsedTimer>
#include <QTimer>
#include <QMessageBox>

namespace bm::test {

TEST_F(FileFixture, GuiRoundTripProgressAndCancel) {
    if (!qEnvironmentVariableIsSet("BM_GUI_TEST_CHILD")) {
        wchar_t exe[32768]{};
        ASSERT_TRUE(GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe))));
        QProcess child;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("BM_GUI_TEST_CHILD", "1");
        env.insert("LOCALAPPDATA", QString::fromStdString(root));
        child.setProcessEnvironment(env);
        child.start(QString::fromWCharArray(exe), {"--gtest_filter=FileFixture.GuiRoundTripProgressAndCancel"});
        ASSERT_TRUE(child.waitForFinished(24000));
        ASSERT_EQ(child.exitCode(), 0) << child.readAllStandardOutput().constData();
        return;
    }
    int argc = 1;
    char name[] = "gui-test";
    char* argv[]{name, nullptr};
    QApplication app(argc, argv);
    MainWindow window;
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    auto field = [&](const char* id) { return window.findChild<QLineEdit*>(id); };
    auto button = [&](const char* id) { return window.findChild<QPushButton*>(id); };
    auto result = window.findChild<QPlainTextEdit*>("result");
    auto nav = window.findChild<QListWidget*>();
    auto wait = [&] {
        QElapsedTimer timer;
        timer.start();
        while (!nav->isEnabled() && timer.elapsed() < 8000) {
            app.processEvents();
            Sleep(1);
        }
        return nav->isEnabled();
    };
    auto src = root + "/源";
    fs.createDirectory(src);
    fs.createDirectory(src + "/空");
    put(src + "/data", std::string(160000, 'x') + std::string("\0y", 2));
    auto base = QString::fromStdString(root);
    EXPECT_FALSE(button("backup")->isEnabled());
    field("source")->setText(base + "/源");
    field("output")->setText(base + "/a.bkm");
    button("backup")->click();
    EXPECT_FALSE(nav->isEnabled());
    ASSERT_TRUE(wait());
    ASSERT_TRUE(result->toPlainText().contains("备份成功")) << result->toPlainText().toStdString();
    EXPECT_EQ(window.findChild<QProgressBar*>()->value(), 100);
    nav->setCurrentRow(1);
    EXPECT_FALSE(field("input")->text().isEmpty());
    field("dest")->setText(base + "/目标");
    button("restore")->click();
    ASSERT_TRUE(wait());
    ASSERT_TRUE(result->toPlainText().contains("还原成功")) << result->toPlainText().toStdString();
    EXPECT_EQ(fs.enumerate(root + "/目标"), fs.enumerate(src));
    EXPECT_EQ(get(root + "/目标/data"), get(src + "/data"));
    button("restore")->click();
    ASSERT_TRUE(wait());
    EXPECT_TRUE(result->toPlainText().contains("空目录"));
    nav->setCurrentRow(0);
    field("output")->setText(base + "/cancel.bkm");
    button("backup")->click();
    button("cancel")->click();
    ASSERT_TRUE(wait());
    EXPECT_TRUE(result->toPlainText().contains("取消"));
    EXPECT_FALSE(fs.exists(root + "/cancel.bkm"));
    window.findChild<QComboBox*>("compression")->setCurrentIndex(BM_LZ77);
    window.findChild<QCheckBox*>("encrypt")->click();
    field("password")->setText("测试口令");
    field("confirm")->setText("测试口令");
    field("output")->setText(base + "/encrypted.bkm");
    button("backup")->click();
    ASSERT_TRUE(wait());
    ASSERT_TRUE(result->toPlainText().contains("备份成功")) << result->toPlainText().toStdString();
    EXPECT_TRUE(field("password")->text().isEmpty());
    nav->setCurrentRow(1);
    field("dest")->setText(base + "/encrypted");
    field("decrypt")->setText("测试口令");
    button("restore")->click();
    ASSERT_TRUE(wait());
    EXPECT_TRUE(field("decrypt")->text().isEmpty());
    EXPECT_EQ(get(root + "/encrypted/data"), get(src + "/data"));
#ifndef BM_DISABLE_VERIFY
    nav->setCurrentRow(4);
    field("verifyPassword")->setText("错误");
    button("verify")->click();
    ASSERT_TRUE(wait());
    EXPECT_TRUE(result->toPlainText().contains("密码错误"));
    field("verifyPassword")->setText("测试口令");
    button("verify")->click();
    ASSERT_TRUE(wait());
    EXPECT_TRUE(field("verifyPassword")->text().isEmpty());
    EXPECT_TRUE(result->toPlainText().contains("验证成功"));
    EXPECT_TRUE(result->toPlainText().contains("LZ77"));
    field("verifyPassword")->setText("测试口令");
    button("verify")->click();
    button("cancel")->click();
    ASSERT_TRUE(wait());
    EXPECT_TRUE(result->toPlainText().contains("取消"));
#endif
    fs.createDirectory(root + "/out");
    nav->setCurrentRow(2);
    ASSERT_TRUE(wait());
    field("scheduleName")->setText("自动任务");
    field("scheduleRoot")->setText(base + "/源");
    field("scheduleDir")->setText(base + "/out");
    button("scheduleSave")->click();
    ASSERT_TRUE(wait());
    bm_schedule_list_result* list{};
    ASSERT_EQ(bm_schedule_list(&list, nullptr), BM_OK);
    EXPECT_EQ(list->count, 1u);
    bm_free(list);
    nav->setCurrentRow(3);
    field("watchRoot")->setText(base + "/源");
    field("watchDir")->setText(base + "/out");
    button("watchToggle")->click();
    ASSERT_TRUE(wait());
    ASSERT_EQ(button("watchToggle")->text(), "停止监测");
    put(src + "/a", "update");
    QElapsedTimer timer;
    timer.start();
    while (fs.enumerate(root + "/out").empty() && timer.elapsed() < 5000) {
        app.processEvents();
        Sleep(50);
    }
    button("watchToggle")->click();
    ASSERT_TRUE(wait());
    EXPECT_EQ(button("watchToggle")->text(), "开启监测");
    EXPECT_EQ(fs.enumerate(root + "/out").size(), 1u);
    // 与手动备份共用源目录，启动线程退出不得触发额外备份。
    button("watchToggle")->click();
    ASSERT_TRUE(wait());
    ASSERT_EQ(button("watchToggle")->text(), "停止监测");
    nav->setCurrentRow(2);
    button("schedulerToggle")->click();
    ASSERT_TRUE(wait());
    ASSERT_EQ(button("schedulerToggle")->text(), "停止调度");
    auto answer = [&](QMessageBox::StandardButton choice) {
        QTimer::singleShot(0, &window, [&, choice] {
            auto box = window.findChild<QMessageBox*>();
            ASSERT_NE(box, nullptr);
            box->button(choice)->click();
        });
        window.close();
    };
    answer(QMessageBox::No);
    ASSERT_TRUE(window.isVisible());
    nav->setCurrentRow(0);
    field("output")->setText(base + "/on-close.bkm");
    field("password")->setText("测试口令");
    field("confirm")->setText("测试口令");
    button("backup")->click();
    EXPECT_FALSE(nav->isEnabled());
    answer(QMessageBox::Yes);
    timer.restart();
    while (window.isVisible() && timer.elapsed() < 8000) {
        app.processEvents();
        Sleep(1);
    }
    EXPECT_FALSE(window.isVisible());
    EXPECT_EQ(fs.enumerate(root + "/out").size(), 1u) << "before subsequent writes";
    put(src + "/later", "after close");
    Sleep(650);
    EXPECT_EQ(fs.enumerate(root + "/out").size(), 1u);
}

} // namespace bm::test
