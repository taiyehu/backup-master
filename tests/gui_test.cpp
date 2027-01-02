#include "file_fixture.h"
#include "gui/main_window.h"
#include "gui/close_dialog.h"
#include "gui/schedule_edit_dialog.h"
#include "gui/tray_controller.h"
#include <QTableView>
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
        ASSERT_TRUE(child.waitForFinished(45000));
        ASSERT_EQ(child.exitCode(), 0) << child.readAllStandardOutput().constData();
        return;
    }
    int argc = 1;
    char name[] = "gui-test";
    char* argv[]{name, nullptr};
    QApplication app(argc, argv);
    {
        FilterDialog dialog(nullptr);
        auto day = dialog.findChild<QDateEdit*>("after-date");
        auto start = dialog.findChild<QTimeEdit*>("after-time");
        auto end = dialog.findChild<QTimeEdit*>("before-time");
        EXPECT_TRUE(day->calendarPopup());
        EXPECT_FALSE(start->calendarPopup());
        EXPECT_EQ(start->time(), QTime(0, 0));
        EXPECT_EQ(end->time(), QTime(23, 59, 59));
        EXPECT_FALSE(start->isEnabled());
        dialog.findChild<QCheckBox*>("after")->click();
        EXPECT_TRUE(start->isEnabled());
        EXPECT_FALSE(end->isEnabled());
        start->setTime(QTime(10, 30, 15));
        TaskOptions one;
        ASSERT_TRUE(dialog.collect(one));
        ASSERT_EQ(one.filters.size(), 1u);
        EXPECT_EQ(one.filters.front().second, QDateTime(day->date(), start->time()).toUTC()
            .toString("yyyy-MM-dd'T'HH:mm:ss").toUtf8());
        dialog.findChild<QCheckBox*>("before")->click();
        end->setTime(QTime(10, 30, 14));
        TaskOptions invalidTime;
        EXPECT_FALSE(dialog.collect(invalidTime));
        end->setTime(start->time());
        TaskOptions same;
        EXPECT_TRUE(dialog.collect(same));
        auto help = dialog.findChild<QPushButton*>("patternHelp");
        ASSERT_NE(help, nullptr);
        EXPECT_EQ(help->text(), "?");
        EXPECT_EQ(help->toolTip(), "查看路径与名称规则");
        QTimer::singleShot(0, &dialog, [&] {
            auto box = dialog.findChild<QMessageBox*>();
            ASSERT_NE(box, nullptr);
            EXPECT_TRUE(box->text().contains("报告?.pdf"));
            EXPECT_TRUE(box->text().contains("排除始终优先"));
            EXPECT_TRUE(box->text().contains("不支持正则表达式"));
            box->accept();
        });
        help->click();
        auto scroll = dialog.findChild<QScrollArea*>();
        ASSERT_NE(scroll, nullptr);
        EXPECT_FALSE(scroll->isAncestorOf(dialog.findChild<QDialogButtonBox*>()));
        dialog.setAttribute(Qt::WA_DontShowOnScreen);
        dialog.resize(610, 430);
        dialog.show();
        app.processEvents();
        EXPECT_GT(scroll->widget()->height(), scroll->viewport()->height());
        auto add = dialog.findChild<QPushButton*>("addRule");
        auto rows = [&] { return dialog.findChildren<QLineEdit*>("ruleValue"); };
        EXPECT_LT(add->mapTo(&dialog, QPoint()).y(), dialog.findChild<QCheckBox*>("file")->mapTo(&dialog, QPoint()).y());
        dialog.load({{"include-path","docs"}, {"exclude-path","cache"}, {"name","*.txt"}, {"exclude-name","临时*"}});
        app.processEvents();
        ASSERT_EQ(rows().size(), 4);
        TaskOptions original;
        ASSERT_TRUE(dialog.collect(original));
        ASSERT_EQ(original.filters.size(), 4u);
        EXPECT_EQ(original.filters[0].first, "include-path");
        EXPECT_EQ(original.filters[1].first, "exclude-path");
        EXPECT_EQ(original.filters[2].first, "name");
        EXPECT_EQ(original.filters[3].first, "exclude-name");
        auto kind = dialog.findChild<QComboBox*>("ruleKind");
        auto pick = dialog.findChild<QPushButton*>("ruleFile");
        EXPECT_TRUE(pick->isVisible());
        kind->setCurrentIndex(1);
        EXPECT_FALSE(pick->isVisible());
        EXPECT_EQ(rows().first()->text(), "docs");
        dialog.findChild<QComboBox*>("ruleMode")->setCurrentIndex(1);
        add->click();
        app.processEvents();
        ASSERT_EQ(rows().size(), 5);
        EXPECT_EQ(dialog.focusWidget(), rows().last());
        rows().last()->setText("   ");
        dialog.findChildren<QPushButton*>("removeRule").at(2)->click();
        TaskOptions rules;
        ASSERT_TRUE(dialog.collect(rules));
        ASSERT_EQ(rules.filters.size(), 3u);
        EXPECT_EQ(rules.filters[0].first, "exclude-name");
        EXPECT_EQ(rules.filters[0].second, "docs");
        EXPECT_EQ(rules.filters[2].second, "临时*");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        dialog.load({{"exclude-name","*.txt"}});
        dialog.findChild<QPushButton*>("removeRule")->click();
        EXPECT_EQ(dialog.findChild<QComboBox*>("ruleMode")->currentIndex(), 0);
        EXPECT_EQ(dialog.findChild<QComboBox*>("ruleKind")->currentIndex(), 0);
        ASSERT_EQ(rows().size(), 1);
        TaskOptions cleared;
        EXPECT_TRUE(dialog.collect(cleared));
        EXPECT_TRUE(cleared.filters.empty());
        dialog.hide();
        dialog.load({{"type","junction"}, {"include-path","a;b"}, {"after","2026-01-01T10:00:00"},
                     {"owner","@current"}, {"min-size","2"}});
        EXPECT_EQ(dialog.findChild<QCheckBox*>("pipe"), nullptr);
        ASSERT_TRUE(dialog.findChild<QCheckBox*>("junction")->isChecked());
        dialog.findChild<QComboBox*>("min-size-unit")->setCurrentIndex(2);
        TaskOptions values;
        ASSERT_TRUE(dialog.collect(values));
        auto contains = [&](QByteArray key, QByteArray value) {
            return std::find(values.filters.begin(), values.filters.end(), std::make_pair(key, value)) != values.filters.end();
        };
        EXPECT_TRUE(contains("after", "2026-01-01T10:00:00"));
        EXPECT_TRUE(contains("owner", "@current"));
        EXPECT_TRUE(contains("min-size", "2097152"));
        EXPECT_TRUE(contains("include-path", "a;b"));
        dialog.findChild<QLineEdit*>("min-size-value")->setText("18446744073709551615");
        TaskOptions invalid;
        EXPECT_FALSE(dialog.collect(invalid));
        dialog.load({{"name","a;b*"}, {"owner","S-1-0-0"}, {"owner","@current"}});
        values.filters.clear();
        ASSERT_TRUE(dialog.collect(values));
        EXPECT_TRUE(contains("name", "a;b*"));
        EXPECT_TRUE(contains("owner", "@current"));
        EXPECT_TRUE(contains("owner", "S-1-0-0"));
        dialog.load({{"type","pipe"}});
        TaskOptions legacy;
        EXPECT_FALSE(dialog.collect(legacy));
        ASSERT_EQ(legacy.filters.size(), 1u);
        EXPECT_EQ(legacy.filters.front().second, "pipe");
        dialog.load({});
        TaskOptions empty;
        EXPECT_TRUE(dialog.collect(empty));
        EXPECT_TRUE(empty.filters.empty());
    }
    LoginStartup login(QString::fromStdString(root) + "/login.ini");
    ASSERT_FALSE(login.enabled());
    ASSERT_TRUE(login.setEnabled(true));
    ASSERT_TRUE(login.enabled());
    ASSERT_TRUE(login.setEnabled(false));
    app.setQuitOnLastWindowClosed(false);
    auto waitClosed = [&](MainWindow& target) {
        QElapsedTimer deadline;
        deadline.start();
        while (target.isVisible() && deadline.elapsed() < 8000) {
            app.processEvents();
            Sleep(1);
        }
        return !target.isVisible();
    };
    auto clickChoice = [](QMessageBox& dialog, const QString& text) {
        for (auto choice : dialog.buttons()) {
            if (choice->text() == text) {
                choice->click();
                return;
            }
        }
        dialog.reject();
        FAIL() << text.toStdString();
    };
    {
        CloseState state;
        state.enabledTasks = 2;
        CloseDialog dialog(nullptr, state, true);
        EXPECT_TRUE(dialog.informativeText().contains("2 个"));
        QTimer::singleShot(0, &dialog, [&] { clickChoice(dialog, "后台运行"); });
        EXPECT_EQ(dialog.choose(), CloseChoice::BACKGROUND);
    }
    auto idleExit = [&](bool fromTray) {
        MainWindow idle(false);
        idle.setAttribute(Qt::WA_DontShowOnScreen);
        idle.show();
        QTimer::singleShot(0, &idle, [&] {
            if (auto box = idle.findChild<QMessageBox*>()) {
                box->reject();
                ADD_FAILURE() << "unexpected close prompt";
            }
        });
        if (fromTray) idle.requestExit();
        else idle.close();
        EXPECT_TRUE(waitClosed(idle));
    };
    idleExit(false);
    MainWindow window(false);
    // 不进入定时页面，验证另一进程创建的任务仍能被主窗口自动接管。
    auto cli = QCoreApplication::applicationDirPath() + "/backup-master.exe";
    auto run = [&](QStringList args) {
        QProcess process;
        process.start(cli, args);
        EXPECT_TRUE(process.waitForFinished(8000));
        EXPECT_EQ(process.exitCode(), 0) << process.readAllStandardError().constData();
        return QString::fromUtf8(process.readAllStandardOutput());
    };
    auto inputFile = root + "/timer.txt";
    put(inputFile, "scheduled");
    fs.createDirectory(root + "/scheduled");
    auto id = run({"schedule", "add", "--task-name", "跨入口", "--source", QString::fromStdString(inputFile),
        "--archive-dir", QString::fromStdString(root + "/scheduled"), "--interval", "1"}).left(36);
    ASSERT_EQ(id.size(), 36);
    for (int i = 0; i < 140; ++i) {
        bm_execution_list* records{};
        ASSERT_EQ(bm_schedule_history(id.toUtf8().constData(), 1, &records, nullptr), BM_OK);
        bool ready = records->count && records->items[0].code == BM_OK && !records->items[0].immediate;
        bm_free(records);
        if (ready) break;
        Sleep(50);
    }
    run({"schedule", "stop", "--id", id});
    ASSERT_TRUE(run({"schedule", "log", "--id", id}).contains("备份成功"));
    ASSERT_FALSE(fs.enumerate(root + "/scheduled").empty());
    run({"schedule", "remove", "--id", id});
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
    ASSERT_NE(button("chooseFile"), nullptr);
    ASSERT_NE(button("chooseFolder"), nullptr);
    field("source")->setText(base + "/源/data");
    EXPECT_FALSE(button("backupFilter")->isEnabled());
    EXPECT_TRUE(field("output")->text().endsWith("data.bkm"));
    field("output")->setText(base + "/single.bkm");
    button("backup")->click();
    ASSERT_TRUE(wait());
    nav->setCurrentRow(1);
    field("dest")->setText(base + "/目标");
    button("restore")->click();
    ASSERT_TRUE(wait());
    EXPECT_EQ(get(root + "/目标/data"), get(src + "/data"));
    EXPECT_TRUE(result->toPlainText().contains("data"));
    nav->setCurrentRow(0);
    field("source")->setText(base + "/源");
    auto enable = window.findChild<QCheckBox*>("backupFilterEnabled");
    EXPECT_FALSE(enable->isChecked());
    EXPECT_FALSE(button("backupFilter")->isEnabled());
    enable->click();
    EXPECT_TRUE(button("backupFilter")->isEnabled());
    auto configure = [&](const char* id, bool apply) {
        QTimer::singleShot(0, &window, [&, apply] {
            auto dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            auto names = dialog->findChild<QLineEdit*>("ruleValue");
            dialog->findChild<QComboBox*>("ruleKind")->setCurrentIndex(1);
            if (!apply) EXPECT_EQ(names->text(), "data");
            names->setText(apply ? "data" : "discard");
            auto buttons = dialog->findChild<QDialogButtonBox*>();
            for (auto action : buttons->buttons()) {
                if (buttons->buttonRole(action) == (apply ? QDialogButtonBox::AcceptRole : QDialogButtonBox::RejectRole)) {
                    action->click();
                    return;
                }
            }
            dialog->reject();
            FAIL();
        });
        button(id)->click();
    };
    configure("backupFilter", true);
    EXPECT_TRUE(window.findChild<QLabel*>("backupFilterSummary")->text().contains("1 类"));
    configure("backupFilter", false);
    field("source")->setText(base + "/源/data");
    EXPECT_FALSE(enable->isEnabled());
    EXPECT_FALSE(button("backupFilter")->isEnabled());
    field("source")->setText(base + "/源");
    enable->click();
    EXPECT_FALSE(button("backupFilter")->isEnabled());
    enable->click();
    configure("backupFilter", false);
    enable->click();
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
    EXPECT_EQ(fs.enumerate(root + "/目标/源"), fs.enumerate(src));
    EXPECT_EQ(get(root + "/目标/源/data"), get(src + "/data"));
    button("restore")->click();
    ASSERT_TRUE(wait());
    EXPECT_TRUE(result->toPlainText().contains("冲突"));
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
    button("restore")->click();
    ASSERT_TRUE(wait());
    EXPECT_TRUE(result->toPlainText().contains("请输入密码"));
    EXPECT_FALSE(fs.exists(root + "/encrypted"));
    field("decrypt")->setText("错误");
    button("restore")->click();
    ASSERT_TRUE(wait());
    EXPECT_TRUE(result->toPlainText().contains("密码错误"));
    EXPECT_FALSE(result->toPlainText().contains("损坏"));
    EXPECT_FALSE(result->toPlainText().contains("访问权限"));
    EXPECT_FALSE(fs.exists(root + "/encrypted"));
    field("decrypt")->setText("测试口令");
    button("restore")->click();
    ASSERT_TRUE(wait());
    EXPECT_TRUE(field("decrypt")->text().isEmpty());
    EXPECT_EQ(get(root + "/encrypted/源/data"), get(src + "/data"));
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
    QTimer::singleShot(0, &window, [&] {
        field("scheduleRoot")->setText(base + "/源");
        auto switcher = window.findChild<QCheckBox*>("scheduleFilterEnabled");
        EXPECT_FALSE(switcher->isChecked());
        switcher->click();
        EXPECT_TRUE(button("scheduleFilter")->isEnabled());
        field("scheduleRoot")->setText(base + "/源/data");
        EXPECT_FALSE(switcher->isEnabled());
        field("scheduleName")->setText("自动任务");
        auto date = window.findChild<QDateEdit*>("scheduleDate");
        auto time = window.findChild<QTimeEdit*>("scheduleTime");
        EXPECT_TRUE(date->calendarPopup());
        EXPECT_FALSE(time->calendarPopup());
        auto future = QDateTime(QDate::currentDate().addDays(3), QTime(15, 0, 0));
        date->setDate(future.date());
        time->setTime(future.time());
        auto spin = [&](int i) { return window.findChild<QSpinBox*>(QString("interval%1").arg(i)); };
        auto preview = window.findChild<QLabel*>("schedulePreview");
        EXPECT_EQ(spin(2)->value(), 1);
        spin(2)->setValue(0);
        button("scheduleSave")->click();
        EXPECT_TRUE(preview->text().contains("4294967295"));
        spin(0)->setValue(7101);
        spin(1)->setValue(6);
        button("scheduleSave")->click();
        EXPECT_TRUE(preview->text().contains("4294967295"));
        spin(0)->setValue(0);
        spin(1)->setValue(1);
        spin(2)->setValue(1);
        spin(3)->setValue(1);
        EXPECT_TRUE(preview->text().contains(schedule::stamp(future.toSecsSinceEpoch())));
        EXPECT_TRUE(preview->text().contains(schedule::stamp(future.addSecs(90060).toSecsSinceEpoch())));
        EXPECT_FALSE(button("scheduleFilter")->isEnabled());
        field("scheduleDir")->setText(base + "/out");
        button("scheduleSave")->click();
    });
    button("scheduleAdd")->click();
    auto table = window.findChild<QTableView*>("scheduleTable");
    ASSERT_NE(table, nullptr);
    EXPECT_EQ(table->model()->index(0, 2).data().toString(), "1 天 1 小时 1 分钟");
    EXPECT_EQ(table->indexWidget(table->model()->index(0, 5))->findChild<QPushButton*>("scheduleMore")->text(), "更多");
    EXPECT_EQ(schedule::nextRun(100, 60, 160), 220);
    EXPECT_EQ(schedule::nextRun(100, 60, 161), 220);
    auto state = [&] { return table->model()->index(0, 1).data().toString(); };
    EXPECT_EQ(state(), "已启动");
    auto toggle = [&] {
        table->indexWidget(table->model()->index(0, 5))->findChild<QPushButton*>("schedulePrimary")->click();
    };
    toggle();
    EXPECT_EQ(state(), "未启动");
    toggle();
    EXPECT_EQ(state(), "已启动");
    ASSERT_TRUE(wait());
    bm_schedule_list_result* list{};
    ASSERT_EQ(bm_schedule_list(&list, nullptr), BM_OK);
    ASSERT_EQ(list->count, 1u);
    EXPECT_TRUE(list->items[0].single_file);
    EXPECT_EQ(list->items[0].interval_seconds, 90060u);
    {
        ScheduleEditDialog edit(&window, list->items, list->revision);
        EXPECT_EQ(edit.findChild<QSpinBox*>("interval1")->value(), 1);
        EXPECT_EQ(edit.findChild<QSpinBox*>("interval2")->value(), 1);
        EXPECT_EQ(edit.findChild<QSpinBox*>("interval3")->value(), 1);
        EXPECT_EQ(edit.findChild<QTimeEdit*>("scheduleTime")->time(), QTime(15, 0, 0));
    }
    EXPECT_TRUE(list->host_running);
    bm_free(list);
    nav->setCurrentRow(3);
    QTimer::singleShot(0, &window, [&] {
        field("scheduleRoot")->setText(base + "/源");
        field("scheduleName")->setText("实时目录");
        window.findChild<QCheckBox*>("scheduleFilterEnabled")->click();
        configure("scheduleFilter", true);
        field("scheduleDir")->setText(base + "/out");
        EXPECT_FALSE(window.findChild<QDateEdit*>("scheduleDate")->isVisible());
        EXPECT_EQ(window.findChild<QSpinBox*>("interval3")->value(), 1);
        button("scheduleSave")->click();
    });
    button("realtimeAdd")->click();
    auto watch = window.findChild<QTableView*>("realtimeTable");
    ASSERT_EQ(watch->model()->rowCount(), 1);
    auto watchState = [&] { return watch->model()->index(0, 1).data().toString(); };
    QElapsedTimer timer;
    timer.start();
    while ((fs.enumerate(root + "/out").empty() || watchState() != "已启动") && timer.elapsed() < 5000) {
        app.processEvents();
        Sleep(50);
    }
    ASSERT_EQ(fs.enumerate(root + "/out").size(), 1u);
    ASSERT_EQ(watchState(), "已启动");
    auto toggleWatch = [&] {
        watch->indexWidget(watch->model()->index(0, 5))->findChild<QPushButton*>("realtimePrimary")->click();
    };
    toggleWatch();
    EXPECT_EQ(watchState(), "未启动");
    toggleWatch();
    // 重新启动监测，无变化时不能重复归档。
    timer.restart();
    while (timer.elapsed() < 1300) {
        app.processEvents();
        Sleep(10);
    }
    ASSERT_EQ(watchState(), "已启动");
    EXPECT_EQ(fs.enumerate(root + "/out").size(), 1u);
    nav->setCurrentRow(2);
    EXPECT_EQ(button("schedulerToggle"), nullptr);
    EXPECT_EQ(state(), "已启动");
    auto answer = [&](MainWindow& target, QString choice, bool tray = false) {
        bool shown = false;
        QObject context;
        QTimer::singleShot(0, &context, [&, choice] {
            auto box = target.findChild<QMessageBox*>();
            if (!box) return;
            shown = true;
            for (auto option : box->buttons()) EXPECT_NE(option->text(), "后台运行");
            clickChoice(*box, choice);
        });
        if (tray) target.requestExit();
        else target.close();
        EXPECT_TRUE(shown);
    };
    answer(window, "取消");
    ASSERT_TRUE(window.isVisible());
    nav->setCurrentRow(0);
    field("output")->setText(base + "/on-close.bkm");
    field("password")->setText("测试口令");
    field("confirm")->setText("测试口令");
    button("backup")->click();
    EXPECT_FALSE(nav->isEnabled());
    answer(window, "取消当前任务并退出");
    window.close();
    timer.restart();
    while (window.isVisible() && timer.elapsed() < 8000) {
        app.processEvents();
        Sleep(1);
    }
    EXPECT_FALSE(window.isVisible());
    EXPECT_EQ(fs.enumerate(root + "/out").size(), 1u) << "before subsequent writes";
    bm_schedule_list_result* monitored{};
    ASSERT_EQ(bm_realtime_task_list(&monitored, nullptr), BM_OK);
    ASSERT_EQ(monitored->count, 1u);
    EXPECT_FALSE(monitored->host_running);
    EXPECT_TRUE(monitored->items->enabled);
    EXPECT_EQ(monitored->items->max_count, 10u);
    ASSERT_EQ(monitored->items->filter_count, 1u);
    EXPECT_STREQ(monitored->items->filters[0].value, "data");
    {
        ScheduleEditDialog edit(&window, monitored->items, monitored->revision, true);
        EXPECT_TRUE(edit.findChild<QCheckBox*>("scheduleFilterEnabled")->isChecked());
        EXPECT_TRUE(edit.findChild<QPushButton*>("scheduleFilter")->isEnabled());
    }
    put(src + "/later", "after close");
    Sleep(650);
    EXPECT_EQ(fs.enumerate(root + "/out").size(), 1u);
    uint64_t removed{};
    ASSERT_EQ(bm_schedule_remove(monitored->items->task_id, monitored->revision, &removed, nullptr), BM_OK);
    bm_free(monitored);
    {
        MainWindow finish(false);
        finish.setAttribute(Qt::WA_DontShowOnScreen);
        finish.show();
        auto path = base + "/finished.bkm";
        finish.findChild<QLineEdit*>("source")->setText(base + "/源/data");
        finish.findChild<QLineEdit*>("output")->setText(path);
        finish.findChild<QPushButton*>("backup")->click();
        answer(finish, "完成本次任务后退出", true);
        ASSERT_TRUE(waitClosed(finish));
        EXPECT_TRUE(fs.exists(path.toStdString()));
    }
    {
        MainWindow scheduled(false);
        scheduled.setAttribute(Qt::WA_DontShowOnScreen);
        scheduled.show();
        answer(scheduled, "退出程序");
        ASSERT_TRUE(waitClosed(scheduled));
    }
    idleExit(true);
    bm_schedule_list_result* saved{};
    ASSERT_EQ(bm_schedule_list(&saved, nullptr), BM_OK);
    ASSERT_EQ(saved->count, 1u);
    EXPECT_TRUE(saved->items->enabled);
    EXPECT_FALSE(saved->host_running);
    ASSERT_EQ(bm_schedule_set_enabled(saved->items->task_id, 0, saved->revision, nullptr), BM_OK);
    auto taskId = QByteArray(saved->items->task_id);
    bm_free(saved);
    idleExit(false);

    // 定时触发和立即执行分别持有不同的工作线程，均需等待取消清理。
    // Release 下小文件可能在对话框显示前已提交。分块写入，保证取样期间仍在压缩。
    {
        std::ofstream payload(std::filesystem::u8path(src + "/data"), std::ios::binary);
        std::string block(1024 * 1024, 'x');
        for (int i = 0; i < 128; ++i) payload.write(block.data(), block.size());
        payload.close();
        ASSERT_TRUE(payload);
    }
    ASSERT_EQ(bm_schedule_list(&saved, nullptr), BM_OK);
    auto task = saved->items[0];
    task.compression = BM_HUFFMAN;
    uint64_t rev{};
    ASSERT_EQ(bm_schedule_update(&task, saved->revision, &rev, nullptr), BM_OK);
    bm_free(saved);
    auto waitRunning = [&] {
        for (int i = 0; i < 500; ++i) {
            bm_schedule_list_result* snapshot{};
            if (bm_schedule_list(&snapshot, nullptr)) return false;
            bool active = snapshot->count && snapshot->items[0].local;
            bm_free(snapshot);
            if (active) return true;
            app.processEvents();
            Sleep(10);
        }
        return false;
    };
    {
        CoreClient immediate;
        int immediateCode = -1;
        immediate.scheduleExecute(taskId, [&](int code, QString) { immediateCode = code; });
        EXPECT_TRUE(immediate.closeState().executing);
        ASSERT_TRUE(waitRunning());
        immediate.cancelScheduled();
        for (int i = 0; i < 500 && immediate.draining(); ++i) {
            app.processEvents();
            Sleep(10);
        }
        EXPECT_EQ(immediateCode, BM_ERR_CANCELLED);
        EXPECT_FALSE(immediate.draining());
        EXPECT_EQ(fs.enumerate(root + "/out").size(), 1u);
    }
    {
        MainWindow active(false);
        active.setAttribute(Qt::WA_DontShowOnScreen);
        active.show();
        ASSERT_EQ(bm_schedule_list(&saved, nullptr), BM_OK);
        task = saved->items[0];
        task.enabled = 1;
        task.first_run = QDateTime::currentSecsSinceEpoch() + 2;
        ASSERT_EQ(bm_schedule_update(&task, saved->revision, &rev, nullptr), BM_OK);
        bm_free(saved);
        ASSERT_TRUE(waitRunning());
        QTimer::singleShot(0, &active, [] {
            bm_schedule_list_result* snapshot{};
            ASSERT_EQ(bm_schedule_list(&snapshot, nullptr), BM_OK);
            EXPECT_TRUE(snapshot->count && snapshot->items[0].local && snapshot->items[0].running);
            bm_free(snapshot);
        });
        answer(active, "取消当前任务并退出");
        ASSERT_TRUE(waitClosed(active));
        bm_execution_list* logs{};
        ASSERT_EQ(bm_schedule_history(taskId.constData(), 1, &logs, nullptr), BM_OK);
        ASSERT_EQ(logs->count, 1u);
        EXPECT_FALSE(logs->items[0].immediate);
        EXPECT_EQ(logs->items[0].code, BM_ERR_CANCELLED);
        bm_free(logs);
        EXPECT_EQ(fs.enumerate(root + "/out").size(), 1u);
        ASSERT_EQ(bm_schedule_list(&saved, nullptr), BM_OK);
        EXPECT_TRUE(saved->items->enabled);
        EXPECT_FALSE(saved->host_running);
        bm_free(saved);
    }
}

} // namespace bm::test
