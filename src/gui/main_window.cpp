#include "main_window.h"
#include "close_dialog.h"
#include "backup_fields.h"
#include "schedule_page.h"
#include "tray_controller.h"
#include <QCloseEvent>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QScrollArea>
#include <QSpinBox>
#include <QTimer>
#include <QDateTimeEdit>
#include <QSignalBlocker>
#include <QDateTime>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <functional>

namespace {

class OperationPage : public QWidget {
public:
    OperationPage(QString title, QString subtitle, QString action) {
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(14);
        auto heading = new QLabel(title);
        heading->setObjectName("heading");
        layout->addWidget(heading);
        layout->addWidget(new QLabel(subtitle));
        form = new QFormLayout;
        form->setVerticalSpacing(14);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        layout->addLayout(form);
        start = new QPushButton(action);
        start->setProperty("primary", true);
        start->setEnabled(false);
        layout->addWidget(start, 0, Qt::AlignRight);
        layout->addStretch();
    }

protected:
    void requirePaths(QLineEdit* a, QLineEdit* b = nullptr) {
        auto update = [=] {
            start->setEnabled(!a->text().trimmed().isEmpty() && (!b || !b->text().trimmed().isEmpty()));
        };
        connect(a, &QLineEdit::textChanged, this, update);
        if (b) connect(b, &QLineEdit::textChanged, this, update);
    }
    QFormLayout* form;
    QPushButton* start;
};

class BackupPage final : public OperationPage {
public:
    explicit BackupPage(std::function<void(QString, QString, OptionsPtr)> startBackup)
        : OperationPage("创建备份", "选择单个文件或文件夹。备份会保留原名，文件夹可按条件筛选。", "开始备份") {
        auto source = pathField(form, "备份源", "选择文件或文件夹", "source", Selection::SOURCE);
        auto archive = pathField(form, "保存到", "选择归档保存路径", "output", Selection::SAVE);
        auto policy = new QComboBox;
        policy->addItems({"生成唯一文件名", "覆盖已有归档", "遇到同名文件时报错"});
        form->addRow("同名文件", policy);
        auto algorithms = new QComboBox;
        algorithms->setObjectName("compression");
        algorithms->addItems({"无压缩", "RLE", "Huffman", "LZ77"});
        auto row = new QHBoxLayout;
        row->addWidget(algorithms, 1);
        auto filter = new QPushButton("筛选…");
        filter->setObjectName("backupFilter");
        connect(source, &QLineEdit::textChanged, this, [=](const QString& path) {
            QFileInfo info(path);
            filter->setEnabled(!info.isFile());
            if (!info.exists() || info.fileName().isEmpty()) return;
            auto suggested = QDir::toNativeSeparators(info.dir().filePath(info.fileName() + ".bkm"));
            if (archive->text().isEmpty() || archive->text() == archive->property("suggested").toString()) {
                archive->setText(suggested);
            }
            archive->setProperty("suggested", suggested);
        });
        auto dialog = new FilterDialog(this);
        connect(filter, &QPushButton::clicked, this, [=] {
            auto edits = dialog->findChildren<QLineEdit*>();
            auto boxes = dialog->findChildren<QCheckBox*>();
            QStringList values;
            QList<bool> checked;
            for (auto edit : edits) values << edit->text();
            for (auto box : boxes) checked << box->isChecked();
            if (dialog->exec() != QDialog::Accepted) {
                for (auto edit : edits) edit->setText(values.takeFirst());
                for (auto box : boxes) box->setChecked(checked.takeFirst());
                return;
            }
            TaskOptions options;
            dialog->collect(options);
            filter->setText(options.filters.empty() ? "筛选…" : "筛选已启用…");
        });
        row->addWidget(filter);
        form->addRow("压缩", row);
        auto encrypt = new QCheckBox("加密");
        encrypt->setObjectName("encrypt");
        auto passwords = new QHBoxLayout;
        auto password = passwordBox("password", "输入密码");
        auto confirm = passwordBox("confirm", "确认密码");
        for (auto edit : {password, confirm}) {
            passwords->addWidget(edit);
            edit->setEnabled(false);
            connect(encrypt, &QCheckBox::toggled, edit, [edit](bool enabled) {
                edit->setEnabled(enabled);
                edit->clear();
            });
        }
        form->addRow(encrypt, passwords);
        start->setObjectName("backup");
        requirePaths(source, archive);
        connect(start, &QPushButton::clicked, this, [=] {
            if (policy->currentIndex() == BM_OVERWRITE_REPLACE &&
                QMessageBox::question(this, "确认覆盖", "若归档已存在，将替换原文件。是否继续？\n" +
                    archive->text(), QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
            auto settings = std::make_shared<TaskOptions>();
            settings->policy = policy->currentIndex();
            settings->compression = algorithms->currentIndex();
            if (filter->isEnabled()) dialog->collect(*settings);
            if (encrypt->isChecked()) {
                if (password->text().isEmpty() || password->text() != confirm->text()) {
                    QMessageBox::warning(this, "密码无效", "请输入两次相同的非空密码。");
                    return;
                }
                settings->password = password->text().toUtf8();
                password->clear();
                confirm->clear();
            }
            startBackup(source->text(), archive->text(), settings);
        });
    }
};

class RestorePage final : public OperationPage {
public:
    explicit RestorePage(std::function<void(QString, QString, OptionsPtr)> startRestore)
        : OperationPage("还原备份", "按原名还原，不覆盖同名文件或文件夹。仅支持 BKM v3。", "开始还原") {
        archive = pathField(form, "归档文件", "选择 .bkm 文件", "input", Selection::OPEN);
        auto dest = pathField(form, "还原位置", "选择存放还原对象的文件夹", "dest", Selection::DIRECTORY);
        start->setObjectName("restore");
        requirePaths(archive, dest);
        auto password = passwordBox("decrypt", "仅加密归档需要密码");
        form->addRow("解密密码", password);
        auto metadata = new QComboBox;
        metadata->addItems({"默认（失败时警告）", "不恢复", "严格（失败时回滚）"});
        form->addRow("元数据", metadata);
        connect(start, &QPushButton::clicked, this, [=] {
            auto settings = std::make_shared<TaskOptions>();
            settings->password = password->text().toUtf8();
            settings->metadata = metadata->currentIndex();
            password->clear();
            startRestore(archive->text(), dest->text(), settings);
        });
    }
    QLineEdit* archive;
};


#ifndef BM_DISABLE_VERIFY
class VerifyPage final : public OperationPage {
public:
    explicit VerifyPage(std::function<void(QString, OptionsPtr)> verify)
        : OperationPage("验证备份", "只读检查整个归档的格式和数据完整性。", "开始验证") {
        archive = pathField(form, "归档文件", "选择 .bkm 文件", "verifyPath", Selection::OPEN);
        auto password = passwordBox("verifyPassword", "仅加密归档需要密码");
        form->addRow("解密密码", password);
        start->setObjectName("verify");
        requirePaths(archive);
        connect(start, &QPushButton::clicked, this, [=] {
            auto settings = std::make_shared<TaskOptions>();
            settings->password = password->text().toUtf8();
            password->clear();
            verify(archive->text(), settings);
        });
    }
    QLineEdit* archive;
};
#endif

class TaskProgressDialog final : public QWidget {
public:
    explicit TaskProgressDialog(CoreClient& client) {
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto row = new QHBoxLayout;
        label = new QLabel("等待开始");
        label->setTextFormat(Qt::PlainText);
        label->setMinimumWidth(0);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        cancel = new QPushButton("取消任务");
        cancel->setObjectName("cancel");
        cancel->setEnabled(false);
        row->addWidget(label, 1);
        row->addWidget(cancel);
        layout->addLayout(row);
        bar = new QProgressBar;
        bar->setValue(0);
        layout->addWidget(bar);
        details = new QPlainTextEdit;
        details->setReadOnly(true);
        details->setObjectName("result");
        details->setMaximumHeight(110);
        layout->addWidget(details);
        connect(cancel, &QPushButton::clicked, this, [this, &client] {
            cancel->setEnabled(false);
            label->setText("正在取消，请等待清理完成…");
            client.cancelCurrent();
        });
        connect(&client, &CoreClient::progress, this, &TaskProgressDialog::updateProgress, Qt::QueuedConnection);
    }

    void begin() {
        details->clear();
        cancel->setEnabled(true);
        updateProgress(0, -1, {});
    }

    void updateProgress(int phase, int percent, QString path) {
        static const QStringList stages{"校验参数", "扫描目录", "写入归档", "还原文件", "校验归档", "清理"};
        if (cancel->isEnabled()) label->setText(stages.value(phase) + "   " + path);
        bar->setRange(0, percent < 0 ? 0 : 100);
        if (percent >= 0) bar->setValue(percent);
    }

    void finish(int code, QString message) {
        cancel->setEnabled(false);
        label->setText(!code ? "已完成" : code == BM_ERR_CANCELLED ? "已取消" : "任务失败");
        bar->setRange(0, 100);
        bar->setValue(code ? 0 : 100);
        details->setPlainText(message);
    }

private:
    QLabel* label;
    QPushButton* cancel;
    QProgressBar* bar;
    QPlainTextEdit* details;
};

} // namespace

MainWindow::MainWindow(bool desktop) {
    cancelTimer = new QTimer(this);
    cancelTimer->setInterval(100);
    connect(cancelTimer, &QTimer::timeout, &client, &CoreClient::cancelScheduled);
    setWindowTitle("BackupMaster 数据备份与还原");
    resize(1040, 720);
    setMinimumSize(760, 640);
    auto root = new QWidget;
    setCentralWidget(root);
    auto layout = new QHBoxLayout(root);
    layout->setSpacing(0);
    layout->setContentsMargins(0, 0, 0, 0);
    auto nav = new QListWidget;
    nav->setFixedWidth(150);
    nav->addItems({"创建备份", "还原备份", "定时备份", "实时备份"});
    auto content = new QVBoxLayout;
    content->setContentsMargins(30, 26, 30, 24);
    auto pages = new QStackedWidget;
    auto status = new TaskProgressDialog(client);
    layout->addWidget(nav);
    layout->addLayout(content);
    content->addWidget(pages, 1);
    content->addWidget(status);
    auto begin = [=] {
        pages->setEnabled(false);
        nav->setEnabled(false);
        status->begin();
    };
    auto backup = new BackupPage([=](QString source, QString target, OptionsPtr settings) {
        begin();
        client.runBackup(source, target, settings);
    });
    auto restore = new RestorePage([=](QString archive, QString dest, OptionsPtr settings) {
        begin();
        client.runRestore(archive, dest, settings);
    });
    pages->addWidget(backup);
    pages->addWidget(restore);
    auto schedule = new SchedulePage(client, desktop);
    if (desktop) tray = new TrayController(this, [nav](bool realtime) { nav->setCurrentRow(realtime ? 3 : 2); }, [this] { requestExit(); });
    auto realtime = new SchedulePage(client, false, true);
    pages->addWidget(schedule);
    pages->addWidget(realtime);
#ifndef BM_DISABLE_VERIFY
    nav->addItem("验证备份");
    auto verify = new VerifyPage([=](QString archive, OptionsPtr settings) {
        begin();
        client.runVerify(archive, settings);
    });
    pages->addWidget(verify);
#endif
    connect(nav, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);
    connect(&client, &CoreClient::backgroundFinished, this, [this] {
        if (exiting) close();
    });
    connect(&client, &CoreClient::shutdownFailed, this, [this](QString reason) {
        if (endingSession) return;
        cancelTimer->stop();
        exiting = false;
        setEnabled(true);
        setWindowTitle("BackupMaster 数据备份与还原");
        if (!isVisible() && tray) tray->restore();
        QMessageBox::warning(this, "后台任务停止失败", reason);
    });
    connect(nav, &QListWidget::currentRowChanged, this, [=](int index) {
        if (pages->widget(index) == schedule) schedule->refresh();
        if (pages->widget(index) == realtime) realtime->refresh();
        for (auto edit : pages->findChildren<QLineEdit*>()) {
            if (edit->echoMode() == QLineEdit::Password) edit->clear();
        }
    });
    nav->setCurrentRow(0);
    connect(&client, &CoreClient::taskFinished, this, [=](int code, QString message, QString path) {
        status->finish(code, message);
        pages->setEnabled(true);
        nav->setEnabled(true);
        if (!path.isEmpty()) {
            restore->archive->setText(path);
#ifndef BM_DISABLE_VERIFY
            verify->archive->setText(path);
#endif
        }
        if (exiting) close();
    });
    setStyleSheet(R"(
        QWidget { font: 14px "Microsoft YaHei UI"; color: #203452; background: #f6f8fc; }
        QLabel#heading { font-size: 24px; font-weight: bold; }
        QListWidget { border: none; background: #142943; padding: 26px 10px; color: #deebff; }
        QListWidget::item { padding: 13px; margin-bottom: 6px; border-radius: 6px; }
        QListWidget::item:selected { background: #275cca; color: white; }
        QLineEdit, QComboBox, QPlainTextEdit, QPushButton {
            background: white; border: 1px solid #ccd6e3; border-radius: 6px; padding: 8px;
        }
        QPushButton { padding: 8px 16px; }
        QPushButton:hover { border-color: #275cca; }
        QPushButton[primary="true"] { background: #2055be; border: none; color: white; padding: 11px 26px; }
        QPushButton:disabled, QPushButton[primary="true"]:disabled { background: #e3eaf3; color: #637693; }
        QProgressBar { background: #e3eaf3; text-align: center; border: none; border-radius: 4px; }
        QProgressBar::chunk { background: #80d7c5; border-radius: 4px; }
    )");
}

bool MainWindow::background() {
    return tray && tray->hideWindow(false);
}

void MainWindow::endSession() {
    endingSession = true;
    if (prompt) prompt->reject();
    close();
}

void MainWindow::requestExit() {
    if (prompt || exiting) return;
    explicitExit = true;
    close();
    explicitExit = false;
}

bool MainWindow::confirmExit() {
    CloseChoice choice = endingSession ? CloseChoice::CANCEL : CloseChoice::FINISH;
    if (!endingSession) {
        const auto state = client.closeState();
        if (state.executing || (!explicitExit && state.automatic())) {
            if (explicitExit && !isVisible() && tray) tray->restore();
            CloseDialog dialog(this, state, !explicitExit && tray && tray->available());
            prompt = &dialog;
            choice = dialog.choose();
            prompt = nullptr;
            if (endingSession) choice = CloseChoice::CANCEL;
            if (choice == CloseChoice::RETURN) return false;
            if (choice == CloseChoice::BACKGROUND) {
                if (!tray || !tray->hideWindow(true))
                    QMessageBox::warning(this, "无法后台运行", "系统托盘不可用，请保留窗口或选择退出。");
                return false;
            }
        }
    }
    exiting = true;
    setEnabled(false);
    setWindowTitle(choice == CloseChoice::CANCEL ? "正在取消并清理… — BackupMaster" :
                                                   "正在等待任务结束… — BackupMaster");
    if (choice == CloseChoice::CANCEL) {
        client.cancelCurrent();
        client.cancelScheduled();
        // 立即备份的线程可能刚启动，尚未向核心登记取消标志。
        cancelTimer->start();
    }
    return true;
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (prompt || (!exiting && !confirmExit())) {
        event->ignore();
        return;
    }
    client.shutdown();
    if (client.busy() || client.draining()) {
        event->ignore();
        return;
    }
    cancelTimer->stop();
    event->accept();
    if (tray) QCoreApplication::quit();
}
