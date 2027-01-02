#pragma once

#include "backup_fields.h"
#include <array>
#include <QGridLayout>
#include <QRegularExpressionValidator>

namespace schedule {
inline constexpr std::array<uint32_t, 5> scales{604800, 86400, 3600, 60, 1};
inline constexpr std::array<const char*, 5> units{"周", "天", "小时", "分钟", "秒"};

inline QString stamp(int64_t time) {
    return time ? QDateTime::fromSecsSinceEpoch(time).toString("yyyy-MM-dd HH:mm:ss") : "—";
}

inline qint64 nextRun(qint64 first, qint64 interval, qint64 now) {
    return first > now ? first : now + interval - (now - first) % interval;
}

inline QString interval(uint32_t seconds) {
    QStringList parts;
    for (size_t i = 0; i < scales.size(); ++i) {
        auto value = seconds / scales[i];
        if (value) parts << QString::number(value) + " " + QString::fromUtf8(units[i]);
        seconds %= scales[i];
    }
    return parts.join(' ');
}
} // namespace schedule

class ScheduleEditDialog final : public QDialog {
public:
    ScheduleEditDialog(QWidget* parent, const bm_schedule_config* task, uint64_t revision, bool realtime = false) : QDialog(parent) {
        setWindowTitle(task ? "编辑任务" : realtime ? "新建实时备份" : "新建定时备份");
        resize(660, 650);
        auto layout = new QVBoxLayout(this);
        auto scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto body = new QWidget;
        auto form = new QFormLayout(body);
        scroll->setWidget(body);
        layout->addWidget(scroll);

        auto name = new QLineEdit;
        name->setObjectName("scheduleName");
        name->setPlaceholderText("用于归档文件名，1～100 个字符，不可重名");
        form->addRow("任务名称", name);
        auto source = pathField(form, "备份源", "选择文件或文件夹", "scheduleRoot", Selection::SOURCE);
        auto directory = pathField(form, "归档目录", "选择归档保存位置", "scheduleDir", Selection::DIRECTORY);
        const auto initial = task && !realtime ? QDateTime::fromSecsSinceEpoch(task->first_run)
                                  : QDateTime::currentDateTime().addSecs(3600);
        auto date = new QDateEdit(initial.date());
        date->setObjectName("scheduleDate");
        date->setCalendarPopup(true);
        date->setDisplayFormat("yyyy-MM-dd");
        auto time = new QTimeEdit(initial.time());
        time->setObjectName("scheduleTime");
        time->setDisplayFormat("HH:mm:ss");
        auto first = new QHBoxLayout;
        first->addWidget(date, 3);
        first->addWidget(time, 2);
        form->addRow("首次执行", first);
        if (realtime) form->setRowVisible(first, false);

        auto period = new QGridLayout;
        std::array<QSpinBox*, 5> fields{};
        uint32_t seconds = task ? task->interval_seconds : realtime ? 60u : 3600u;
        for (size_t i = 0; i < fields.size(); ++i) {
            auto field = new QSpinBox;
            fields[i] = field;
            field->setObjectName(QString("interval%1").arg(i));
            field->setRange(0, int((i ? schedule::scales[i - 1] - 1 : UINT32_MAX) / schedule::scales[i]));
            field->setSuffix(" " + QString::fromUtf8(schedule::units[i]));
            field->setValue(int(seconds / schedule::scales[i]));
            seconds %= schedule::scales[i];
            period->addWidget(field, int(i / 3), int(i % 3));
        }
        form->addRow(realtime ? "最小间隔" : "执行间隔", period);
        auto durationSeconds = [fields] {
            uint64_t seconds = 0;
            for (size_t i = 0; i < fields.size(); ++i)
                seconds += uint64_t(fields[i]->value()) * schedule::scales[i];
            return seconds;
        };
        auto startTime = [=] { return QDateTime(date->date(), time->time()); };
        auto preview = new QLabel;
        preview->setObjectName("schedulePreview");
        preview->setWordWrap(true);
        auto enabled = new QCheckBox("创建后启动");
        enabled->setChecked(!task || task->enabled);
        if (!task) form->addRow(enabled);
        form->addRow(realtime ? "触发规则" : "计划预览", preview);
        auto updatePreview = [=] {
            auto duration = durationSeconds();
            auto start = startTime();
            if (!duration || duration > UINT32_MAX)
                return preview->setText("间隔须为 1～4294967295 秒。");
            if (realtime) return preview->setText("首次启动建立全量备份。静默 5 秒或连续变化 5 分钟后，满足最小间隔即备份。");
            if (!start.isValid() || start.toSecsSinceEpoch() < 0)
                return preview->setText("首次执行时间无效。");
            auto next = schedule::nextRun(start.toSecsSinceEpoch(), qint64(duration), QDateTime::currentSecsSinceEpoch());
            preview->setText(QString(enabled->isChecked() ? "" : "启动后按以下计划执行\n") +
                "下次执行    " + schedule::stamp(next) + "\n再次执行    " + schedule::stamp(next + qint64(duration)));
        };
        connect(date, &QDateEdit::dateChanged, this, updatePreview);
        connect(time, &QTimeEdit::timeChanged, this, updatePreview);
        for (auto field : fields) connect(field, &QSpinBox::valueChanged, this, updatePreview);
        connect(enabled, &QCheckBox::toggled, this, updatePreview);
        auto timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, updatePreview);
        timer->start(1000);
        updatePreview();

        auto retention = new QHBoxLayout;
        auto limit = [&](QString text, uint32_t n) {
            auto check = new QCheckBox(text);
            auto spin = new QLineEdit(QString::number(n ? n : 7));
            spin->setValidator(new QRegularExpressionValidator(QRegularExpression("[1-9][0-9]{0,9}"), spin));
            check->setChecked(n != 0);
            spin->setEnabled(n != 0);
            connect(check, &QCheckBox::toggled, spin, &QLineEdit::setEnabled);
            retention->addWidget(check);
            retention->addWidget(spin);
            return spin;
        };
        auto count = limit("份数", task ? task->max_count : realtime ? 10 : 0);
        auto days = limit("天数", task ? task->max_age_days : 0);
        form->addRow("保留上限", retention);
        form->addRow(new QLabel("成功后清理超过任一上限的旧归档，始终保留最新一份。"));
        auto toggle = new QCheckBox("高级设置");
        form->addRow(toggle);
        auto advanced = new QWidget;
        auto options = new QFormLayout(advanced);
        form->addRow(advanced);
        auto compression = new QComboBox;
        compression->addItems({"无压缩", "RLE", "Huffman", "LZ77"});
        auto policy = new QComboBox;
        policy->addItems({"唯一命名", "覆盖", "冲突报错"});
        auto select = new QPushButton("筛选…");
        select->setObjectName("scheduleFilter");
        auto processing = new QHBoxLayout;
        for (auto box : {compression, policy}) processing->addWidget(box);
        processing->addWidget(select);
        options->addRow("处理选项", processing);
        auto filters = new FilterDialog(this, source);
        connect(select, &QPushButton::clicked, this, [filters] {
            TaskOptions old;
            filters->collect(old);
            if (filters->exec() != Accepted) filters->load(old.filters);
        });
        auto encrypted = new QCheckBox("加密归档");
        auto password = passwordBox("scheduleSecret", task && task->encrypted ? "留空沿用原密码" : "输入密码");
        auto confirm = passwordBox("scheduleConfirm", "再次输入密码");
        options->addRow(encrypted, password);
        options->addRow("确认密码", confirm);
        auto hint = new QLabel("密码由当前 Windows 用户保护。更换密码后，旧归档仍需原密码。");
        hint->setWordWrap(true);
        options->addRow(hint);
        auto security = [=](bool on) {
            for (auto edit : {password, confirm}) {
                edit->clear();
                edit->setEnabled(on);
            }
        };
        security(false);
        connect(encrypted, &QCheckBox::toggled, this, security);
        connect(toggle, &QCheckBox::toggled, advanced, &QWidget::setVisible);
        advanced->hide();
        connect(source, &QLineEdit::textChanged, this, [=](QString path) {
            QFileInfo info(path);
            select->setEnabled(!info.isFile());
            if (!task && !name->isModified()) name->setText(info.fileName());
        });
        if (task) {
            source->setText(QString::fromUtf8(task->source_root));
            directory->setText(QString::fromUtf8(task->archive_dir));
            name->setText(QString::fromUtf8(task->name));
            compression->setCurrentIndex(task->compression);
            policy->setCurrentIndex(task->overwrite);
            encrypted->setChecked(task->encrypted);
            TaskOptions old;
            for (uint32_t i = 0; i < task->filter_count; ++i)
                old.filters.emplace_back(task->filters[i].key, task->filters[i].value);
            filters->load(old.filters);
            toggle->setChecked(task->credential_error);
        }

        auto message = new QLabel;
        message->setWordWrap(true);
        layout->addWidget(message);
        auto buttons = new QDialogButtonBox;
        auto save = buttons->addButton("保存任务", QDialogButtonBox::AcceptRole);
        save->setObjectName("scheduleSave");
        save->setProperty("primary", true);
        connect(buttons->addButton("取消", QDialogButtonBox::RejectRole), &QPushButton::clicked, this, &QDialog::reject);
        layout->addWidget(buttons);
        connect(save, &QPushButton::clicked, this, [=] {
            auto duration = durationSeconds();
            if (!startTime().isValid() || startTime().toSecsSinceEpoch() < 0)
                return message->setText("首次执行时间无效。");
            auto valid = [](QLineEdit* field) { return !field->isEnabled() || field->text().toUInt() > 0; };
            if (!duration || duration > UINT32_MAX || !valid(count) || !valid(days))
                return message->setText("周期秒数和保留上限须介于 1 和 4294967295 之间。");
            if (encrypted->isChecked() && (password->text() != confirm->text() ||
                ((!task || !task->encrypted || task->credential_error) && password->text().isEmpty()))) {
                toggle->setChecked(true);
                return message->setText("请填写并确认加密密码。");
            }
            if (policy->currentIndex() == BM_OVERWRITE_REPLACE &&
                QMessageBox::question(this, "覆盖确认", "允许替换同名归档？") != QMessageBox::Yes) return;
            AutomationInput input;
            if (task) input.id = task->task_id;
            input.source = source->text().toUtf8();
            input.directory = directory->text().toUtf8();
            input.name = name->text().trimmed().toUtf8();
            input.options.password = password->text().toUtf8();
            if (select->isEnabled() && !filters->collect(input.options)) {
                QMessageBox::warning(this, "筛选条件", "请在高级设置中重新设置筛选条件。");
                return;
            }
            input.bind();
            auto& c = input.config;
            c.enabled = enabled->isChecked();
            c.encrypted = encrypted->isChecked();
            c.password = input.options.password.constData();
            c.compression = compression->currentIndex();
            c.overwrite = policy->currentIndex();
            c.first_run = startTime().toSecsSinceEpoch();
            c.interval_seconds = uint32_t(duration);
            c.max_count = count->isEnabled() ? count->text().toUInt() : 0;
            c.max_age_days = days->isEnabled() ? days->text().toUInt() : 0;
            bm_error error{};
            char id[37]{};
            uint64_t updated{};
            int code = task ? (realtime ? bm_realtime_task_update : bm_schedule_update)(&c, revision, &updated, &error)
                            : (realtime ? bm_realtime_task_create : bm_schedule_create)(&c, revision, id, &updated, &error);
            if (code) return message->setText(QString::fromUtf8(error.message));
            password->clear();
            confirm->clear();
            accept();
        });
    }
};
