#include "main_window.h"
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

enum class Selection { DIRECTORY, OPEN, SAVE };

QLineEdit* pathField(QFormLayout* form, QString label, QString hint, QString id, Selection mode) {
    auto row = new QHBoxLayout;
    auto field = new QLineEdit;
    field->setPlaceholderText(hint);
    field->setObjectName(id);
    field->setClearButtonEnabled(true);
    auto browse = new QPushButton("浏览…");
    row->addWidget(field);
    row->addWidget(browse);
    form->addRow(label, row);
    QObject::connect(browse, &QPushButton::clicked, field, [=] {
        QString path;
        const QString filter = "备份归档 (*.bkm)";
        if (mode == Selection::DIRECTORY) {
            path = QFileDialog::getExistingDirectory(field, label, field->text());
        } else if (mode == Selection::SAVE) {
            path = QFileDialog::getSaveFileName(field, label, field->text(), filter, nullptr,
                                                 QFileDialog::DontConfirmOverwrite);
            if (!path.isEmpty() && !path.endsWith(".bkm", Qt::CaseInsensitive)) path += ".bkm";
        } else {
            path = QFileDialog::getOpenFileName(field, label, field->text(), filter);
        }
        if (!path.isEmpty()) field->setText(QDir::toNativeSeparators(path));
    });
    return field;
}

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

QLineEdit* passwordBox(const char* id, const QString& hint) {
    auto field = new QLineEdit;
    field->setEchoMode(QLineEdit::Password);
    field->setObjectName(id);
    field->setPlaceholderText(hint);
    return field;
}

class FilterDialog : public QDialog {
public:
    explicit FilterDialog(QWidget* parent) : QDialog(parent) {
        setWindowTitle("筛选备份条目");
        resize(640, 480);
        auto form = new QFormLayout(this);
        form->addRow(new QLabel("留空表示不限，多项以分号分隔。路径相对源目录，排除优先。"));
        auto field = [&](const char* key, QString label, QString hint) {
            auto edit = new QLineEdit;
            edit->setObjectName(key);
            edit->setPlaceholderText(hint);
            form->addRow(label, edit);
        };
        field("include-path", "包含路径", "文档;图片/旅行");
        field("exclude-path", "排除路径", "缓存;文档/草稿");
        field("name", "名称", "*.txt;报告?.pdf");
        auto types = new QHBoxLayout;
        auto labels = QStringList{"文件", "目录", "软链接", "硬链接", "管道", "设备", "套接字"};
        auto keys = QStringList{"file", "dir", "symlink", "hardlink", "pipe", "device", "socket"};
        for (int i = 0; i < labels.size(); ++i) {
            auto box = new QCheckBox(labels[i]);
            box->setObjectName(keys[i]);
            types->addWidget(box);
        }
        form->addRow("类型", types);
        field("after", "修改起点", "UTC YYYY-MM-DD 或 YYYY-MM-DDThh:mm:ss");
        field("before", "修改终点", "UTC YYYY-MM-DD 或 YYYY-MM-DDThh:mm:ss");
        field("min-size", "最小字节数", "含此值");
        field("max-size", "最大字节数", "含此值");
        field("owner", "属主", "用户名称或 SID");
        auto buttons = new QDialogButtonBox;
        connect(buttons->addButton("应用", QDialogButtonBox::AcceptRole), &QPushButton::clicked, this, &QDialog::accept);
        connect(buttons->addButton("取消", QDialogButtonBox::RejectRole), &QPushButton::clicked, this, &QDialog::reject);
        form->addRow(buttons);
    }

    void load(const std::vector<std::pair<QByteArray, QByteArray>>& values) {
        for (auto edit : findChildren<QLineEdit*>()) edit->clear();
        for (auto box : findChildren<QCheckBox*>()) box->setChecked(false);
        for (auto& field : values) {
            if (field.first == "type") {
                if (auto box = findChild<QCheckBox*>(QString::fromUtf8(field.second))) box->setChecked(true);
            } else if (auto edit = findChild<QLineEdit*>(QString::fromUtf8(field.first))) {
                if (!edit->text().isEmpty()) edit->insert(";");
                edit->insert(QString::fromUtf8(field.second));
            }
        }
    }

    void collect(TaskOptions& settings) const {
        for (auto edit : findChildren<QLineEdit*>()) {
            for (auto item : edit->text().split(';', Qt::SkipEmptyParts)) {
                settings.filters.emplace_back(edit->objectName().toUtf8(), item.trimmed().toUtf8());
            }
        }
        for (auto box : findChildren<QCheckBox*>()) {
            if (box->isChecked()) settings.filters.emplace_back("type", box->objectName().toUtf8());
        }
    }
};

class BackupPage final : public OperationPage {
public:
    explicit BackupPage(std::function<void(QString, QString, OptionsPtr)> startBackup)
        : OperationPage("创建备份", "将普通文件和空目录保存到一个 .bkm 归档。", "开始备份") {
        auto source = pathField(form, "源目录", "选择待备份的文件夹", "source", Selection::DIRECTORY);
        auto archive = pathField(form, "保存到", "选择源目录外的归档文件", "output", Selection::SAVE);
        auto policy = new QComboBox;
        policy->addItems({"生成唯一文件名", "覆盖已有归档", "遇到同名文件时报错"});
        form->addRow("同名文件", policy);
        auto algorithms = new QComboBox;
        algorithms->setObjectName("compression");
        algorithms->addItems({"无压缩", "RLE", "Huffman", "LZ77"});
        auto row = new QHBoxLayout;
        row->addWidget(algorithms, 1);
        auto filter = new QPushButton("筛选…");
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
            dialog->collect(*settings);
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
        : OperationPage("还原备份", "先校验整个归档，再将文件写入新目录或空目录。", "开始还原") {
        archive = pathField(form, "归档文件", "选择 .bkm 文件", "input", Selection::OPEN);
        auto dest = pathField(form, "目标目录", "选择空目录，或输入新目录路径", "dest", Selection::DIRECTORY);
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

struct AutomationInput {
    QByteArray id, name, source, directory, prefix;
    TaskOptions options;
    bm_schedule_config config{};
    std::vector<bm_filter> fields;

    void bind() {
        config.struct_size = sizeof(config);
        config.task_id = id.constData();
        config.name = name.constData();
        config.source_root = source.constData();
        config.archive_dir = directory.constData();
        config.prefix = prefix.constData();
        for (auto& f : options.filters) fields.push_back({f.first.constData(), f.second.constData()});
        config.filters = fields.data();
        config.filter_count = uint32_t(fields.size());
    }
};

class AutomationPage : public QWidget {
public:
    AutomationPage(CoreClient& owner, bool watch) : client(owner), realtime(watch) {
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto heading = new QLabel(watch ? "实时备份" : "定时备份");
        heading->setObjectName("heading");
        layout->addWidget(heading);
        auto scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto body = new QWidget;
        auto form = new QFormLayout(body);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        scroll->setWidget(body);
        layout->addWidget(scroll, 1);
        if (!watch) {
            auto row = new QHBoxLayout;
            tasks = new QComboBox;
            tasks->setMinimumContentsLength(12);
            tasks->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            row->addWidget(tasks, 1);
            auto refresh = new QPushButton("刷新");
            row->addWidget(refresh);
            form->addRow("定时任务", row);
            connect(refresh, &QPushButton::clicked, this, [this] { reload(); });
            connect(tasks, &QComboBox::currentIndexChanged, this, [this](int i) { if (i >= 0) select(i); });
            name = new QLineEdit;
            name->setObjectName("scheduleName");
            enabled = new QCheckBox("启用");
            auto fields = new QHBoxLayout;
            fields->addWidget(name);
            fields->addWidget(enabled);
            form->addRow("任务名称", fields);
        }
        source = pathField(form, watch ? "监视目录" : "源目录", "选择文件夹",
                           watch ? "watchRoot" : "scheduleRoot", Selection::DIRECTORY);
        directory = pathField(form, "归档目录", "选择源目录外的文件夹",
                              watch ? "watchDir" : "scheduleDir", Selection::DIRECTORY);
        prefix = new QLineEdit("backup");
        form->addRow("归档前缀", prefix);
        if (!watch) {
            auto limits = new QHBoxLayout;
            auto number = [&](const char* unit, int low) {
                auto spin = new QSpinBox;
                spin->setRange(low, INT_MAX);
                spin->setSuffix(unit);
                limits->addWidget(spin);
                return spin;
            };
            interval = number(" 秒", 1);
            count = number(" 份", 0);
            days = number(" 天", 0);
            form->addRow("周期与保留", limits);
            form->addRow(new QLabel("保留份数或天数设为 0 可关闭该项。仅成功备份后清理。"));
            first = new QDateTimeEdit;
            first->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
            first->setCalendarPopup(true);
            form->addRow("首次执行", first);
        }
        auto settings = new QHBoxLayout;
        compression = new QComboBox;
        compression->addItems({"无压缩", "RLE", "Huffman", "LZ77"});
        overwrite = new QComboBox;
        overwrite->addItems({"唯一命名", "覆盖", "冲突报错"});
        settings->addWidget(compression);
        settings->addWidget(overwrite);
        filters = new FilterDialog(this);
        auto choose = new QPushButton("筛选…");
        settings->addWidget(choose);
        connect(choose, &QPushButton::clicked, this, [this] {
            TaskOptions old;
            filters->collect(old);
            if (filters->exec() != QDialog::Accepted) filters->load(old.filters);
        });
        form->addRow("处理选项", settings);
        encrypted = new QCheckBox("加密");
        password = passwordBox(watch ? "watchSecret" : "scheduleSecret", "仅本次会话有效，重启后需重新输入");
        password->setEnabled(false);
        connect(encrypted, &QCheckBox::toggled, this, [this](bool on) {
            password->clear();
            password->setEnabled(on);
        });
        form->addRow(encrypted, password);
        auto actions = new QHBoxLayout;
        if (!watch) {
            auto save = new QPushButton("保存任务");
            save->setObjectName("scheduleSave");
            auto remove = new QPushButton("删除");
            auto secret = new QPushButton("设置会话密码");
            for (auto b : {save, remove, secret}) actions->addWidget(b);
            connect(save, &QPushButton::clicked, this, [this] { execute(Action::SAVE); });
            connect(remove, &QPushButton::clicked, this, [this] {
                if (tasks->currentIndex() > 0 &&
                    QMessageBox::question(this, "删除任务", "确认删除任务？已有归档将保留。") == QMessageBox::Yes)
                    execute(Action::REMOVE);
            });
            connect(secret, &QPushButton::clicked, this, [this] { execute(Action::SECRET); });
        }
        toggle = new QPushButton;
        toggle->setObjectName(watch ? "watchToggle" : "schedulerToggle");
        toggle->setProperty("primary", true);
        connect(toggle, &QPushButton::clicked, this, [this] { execute(running ? Action::STOP : Action::START); });
        actions->addWidget(toggle);
        layout->addLayout(actions);
        message = new QLabel;
        message->setTextFormat(Qt::PlainText);
        message->setWordWrap(true);
        layout->addWidget(message);
        updateState();

        auto timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this] {
            if (!isVisible() || !isEnabled()) return;
            client.readHistory([this](QString text) {
                if (isVisible() && isEnabled()) history(text);
            });
        });
        timer->start(1500);
    }

    std::function<void(QString)> history = [](QString) {};
    void ensureLoaded() {
        if (!list && !realtime) reload();
    }

private:
    enum class Action { SAVE, REMOVE, START, STOP, SECRET };

    void updateState() {
        toggle->setText(realtime ? (running ? "停止监测" : "开启监测") : (running ? "停止调度" : "启动调度"));
        message->setText(running ? "运行中" : "未启动");
    }

    void reload(QString selected = {}) {
        auto result = std::make_shared<decltype(list)>(nullptr, bm_free);
        client.runManagement([result](bm_error& error) {
            bm_schedule_list_result* raw{};
            int code = bm_schedule_list(&raw, &error);
            result->reset(raw);
            return code;
        }, [this, selected, result](int code, QString text) {
            if (code) {
                message->setText(text);
                return;
            }
            list = std::move(*result);
            populate(selected);
        });
    }

    void populate(const QString& selected) {
        QSignalBlocker block(tasks);
        tasks->clear();
        tasks->addItem("＋ 新建任务");
        int index = 0;
        for (uint64_t i = 0; i < list->count; ++i) {
            auto& c = list->items[i];
            QString next = c.enabled ? QDateTime::fromSecsSinceEpoch(c.next_run).toString("MM-dd HH:mm:ss") : "停用";
            tasks->addItem(QString::fromUtf8(c.name) + " · " + next + " " + QString::fromUtf8(c.last_status));
            if (selected == QString::fromUtf8(c.task_id)) index = int(i + 1);
        }
        tasks->setCurrentIndex(index);
        select(index);
    }

    void select(int i) {
        bm_schedule_config blank{};
        blank.enabled = 1;
        blank.prefix = "backup";
        blank.interval_seconds = 3600;
        blank.first_run = QDateTime::currentSecsSinceEpoch() + 3600;
        const auto& c = i ? list->items[i - 1] : blank;
        name->setText(QString::fromUtf8(c.name));
        source->setText(QString::fromUtf8(c.source_root));
        directory->setText(QString::fromUtf8(c.archive_dir));
        prefix->setText(QString::fromUtf8(c.prefix));
        enabled->setChecked(c.enabled != 0);
        encrypted->setChecked(c.encrypted != 0);
        password->clear();
        interval->setValue(int(c.interval_seconds));
        first->setDateTime(QDateTime::fromSecsSinceEpoch(c.first_run));
        count->setValue(int(c.max_count));
        days->setValue(int(c.max_age_days));
        compression->setCurrentIndex(c.compression);
        overwrite->setCurrentIndex(c.overwrite);
        TaskOptions opts;
        for (uint32_t j = 0; j < c.filter_count; ++j) opts.filters.emplace_back(c.filters[j].key, c.filters[j].value);
        filters->load(opts.filters);
    }

    void execute(Action action) {
        if (client.busy()) return;
        if ((action == Action::SAVE || (realtime && action == Action::START)) &&
            overwrite->currentIndex() == BM_OVERWRITE_REPLACE &&
            QMessageBox::question(this, "覆盖确认", "允许自动任务替换同名归档？") != QMessageBox::Yes) return;
        auto input = std::make_shared<AutomationInput>();
        input->source = source->text().toUtf8();
        input->directory = directory->text().toUtf8();
        input->prefix = prefix->text().toUtf8();
        input->options.password = password->text().toUtf8();
        password->clear();
        filters->collect(input->options);
        auto& c = input->config;
        c.compression = compression->currentIndex();
        c.overwrite = overwrite->currentIndex();
        c.encrypted = encrypted->isChecked();
        uint64_t revision{};
        if (!realtime) {
            if (!list) { reload(); return; }
            revision = list->revision;
            auto i = tasks->currentIndex();
            if (i > 0) input->id = list->items[i - 1].task_id;
            input->name = name->text().toUtf8();
            c.enabled = enabled->isChecked();
            c.interval_seconds = interval->value();
            c.max_count = count->value();
            c.max_age_days = days->value();
            c.first_run = first->dateTime().toSecsSinceEpoch();
        }
        input->bind();
        auto session = std::make_shared<uint64_t>(sessionId);
        bool watch = realtime;
        auto owner = &client;
        client.runManagement([=](bm_error& error) mutable -> int {
            auto& cfg = input->config;
            const char* secret = input->options.password.constData();
            if (action == Action::START) {
                return watch ? bm_realtime_start(&cfg, secret, CoreClient::onRealtimeProgress, owner, session.get(), &error)
                             : bm_scheduler_start(&error);
            }
            if (action == Action::STOP) return watch ? bm_realtime_stop(*session, &error) : bm_scheduler_stop(&error);
            if (action == Action::REMOVE) return bm_schedule_remove(cfg.task_id, revision, &revision, &error);
            if (action == Action::SECRET) return bm_schedule_set_secret(cfg.task_id, secret, &error);
            if (!input->id.isEmpty()) return bm_schedule_update(&cfg, revision, &revision, &error);
            char id[37]{};
            int code = bm_schedule_create(&cfg, revision, id, &revision, &error);
            if (!code) input->id = id;
            return code;
        }, [=](int code, QString text) {
            input->options.clearPassword();
            if (code) { message->setText(text); return; }
            if (action == Action::START || action == Action::STOP) {
                running = action == Action::START;
                sessionId = running ? *session : 0;
                if (realtime) client.realtimeId = sessionId;
                else client.schedulerRunning = running;
            }
            updateState();
            if (!realtime) reload(QString::fromUtf8(input->id));
            if (action == Action::SAVE) message->setText(input->config.encrypted ?
                "配置已保存。请启动调度，输入密码并点击设置会话密码。" : "配置已保存");
            if (action == Action::REMOVE) message->setText("已删除任务，归档已保留");
            if (action == Action::SECRET) message->setText("已更新会话密码");
        });
    }

    CoreClient& client;
    bool realtime, running{};
    uint64_t sessionId{};
    std::unique_ptr<bm_schedule_list_result, decltype(&bm_free)> list{nullptr, bm_free};
    QComboBox *tasks{}, *compression{}, *overwrite{};
    QLineEdit *name{}, *source{}, *directory{}, *prefix{}, *password{};
    QCheckBox *enabled{}, *encrypted{};
    QSpinBox *interval{}, *days{}, *count{};
    QDateTimeEdit* first{};
    FilterDialog* filters{};
    QPushButton* toggle{};
    QLabel* message{};
};

class SchedulePage final : public AutomationPage {
public:
    explicit SchedulePage(CoreClient& owner) : AutomationPage(owner, false) {}
};

class RealtimePage final : public AutomationPage {
public:
    explicit RealtimePage(CoreClient& owner) : AutomationPage(owner, true) {}
};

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

    void showHistory(const QString& text) { details->setPlainText(text); }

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

MainWindow::MainWindow() {
    setWindowTitle("BackupMaster 数据备份与还原");
    resize(880, 690);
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
    auto schedule = new SchedulePage(client);
    auto realtime = new RealtimePage(client);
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
    schedule->history = realtime->history = [status](QString text) { status->showHistory(text); };
    connect(&client, &CoreClient::realtimeProgress, this, [=](QString text) {
        if (!client.busy() && realtime->isVisible()) status->showHistory(text);
    }, Qt::QueuedConnection);
    connect(&client, &CoreClient::managementBusy, this, [=](bool active) {
        pages->setEnabled(!active);
        nav->setEnabled(!active);
        if (!active && exiting) close();
    });
    connect(nav, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);
    connect(&client, &CoreClient::backgroundFinished, this, [this] {
        if (exiting) close();
    });
    connect(&client, &CoreClient::shutdownFailed, this, [this](QString reason) {
        exiting = false;
        setEnabled(true);
        QMessageBox::warning(this, "后台任务停止失败", reason);
    });
    connect(nav, &QListWidget::currentRowChanged, this, [=](int index) {
        if (pages->widget(index) == schedule) schedule->ensureLoaded();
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

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!exiting && QMessageBox::question(this, "退出 BackupMaster",
            client.busy() ? "取消当前任务并在清理完成后退出？" : "确认退出？",
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        event->ignore();
        return;
    }
    exiting = true;
    setEnabled(false);
    client.cancelCurrent();
    if (!client.managing() && (client.realtimeId || client.schedulerRunning)) client.shutdown();
    if (client.busy() || client.draining()) event->ignore();
    else event->accept();
}
