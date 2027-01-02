#pragma once

#include "schedule_edit_dialog.h"
#include "tray_controller.h"
#include <QStandardItemModel>
#include <QTableView>
#include <QHeaderView>
#include <QPointer>

namespace schedule {
inline QString result(int code) {
    switch (code) {
    case -1: return "—";
    case BM_OK: return "成功";
    case BM_ERR_BUSY: return "已跳过";
    case BM_ERR_CANCELLED: return "已取消";
    default: return "失败";
    }
}

inline QString state(const bm_schedule_config& task) {
    if (!task.enabled && QString::fromUtf8(task.last_status).startsWith("请修复筛选条件"))
        return "未启动（请修复筛选）";
    return task.running ? "备份中" : task.enabled && !task.credential_error ? "已启动" : "未启动";
}

class ScheduleDetailDialog final : public QDialog {
public:
    ScheduleDetailDialog(QWidget* parent, const bm_schedule_config& task, bool realtime = false) : QDialog(parent) {
        setWindowTitle("任务详情");
        resize(580, 420);
        auto layout = new QVBoxLayout(this);
        auto text = new QPlainTextEdit;
        text->setReadOnly(true);
        layout->addWidget(text);
        QStringList lines{QString::fromUtf8(task.name) + "    " + state(task), QString::fromUtf8(task.task_id),
            QString(task.single_file ? "文件  " : "目录  ") + QString::fromUtf8(task.source_root),
            "归档目录  " + QString::fromUtf8(task.archive_dir),
        };
        if (realtime) {
            lines << "监测变化，静默 5 秒或连续变化 5 分钟后触发"
                  << "最小间隔  " + interval(task.interval_seconds);
        } else {
            lines << "首次执行  " + stamp(task.first_run) << "执行周期  " + interval(task.interval_seconds)
                  << "下次执行  " + stamp(task.next_run);
        }
        lines.append(QStringList{
            QString("保留上限  %1 份 / %2 天（0 表示不限）").arg(task.max_count).arg(task.max_age_days),
            QStringList{"无压缩","RLE","Huffman","LZ77"}.value(task.compression) +
                QString(task.encrypted ? "    加密" : "    未加密") + "    " +
                QStringList{"唯一命名","覆盖","冲突报错"}.value(task.overwrite),
            "上次结果  " + QString::fromUtf8(task.last_status)});
        if (task.credential_error) lines << "本地凭据不可用，请编辑并重新输入密码。";
        for (uint32_t i = 0; i < task.filter_count; ++i)
            lines << QString::fromUtf8(task.filters[i].key) + "  " + QString::fromUtf8(task.filters[i].value);
        text->setPlainText(lines.join('\n'));
    }
};

class ScheduleHistoryDialog final : public QDialog {
public:
    ScheduleHistoryDialog(QWidget* parent, const char* id) : QDialog(parent) {
        setWindowTitle("执行记录");
        resize(640, 400);
        auto layout = new QVBoxLayout(this);
        auto text = new QPlainTextEdit;
        text->setReadOnly(true);
        layout->addWidget(text);
        bm_error error{};
        bm_execution_list* raw{};
        if (bm_schedule_history(id, 100, &raw, &error)) {
            text->setPlainText(QString::fromUtf8(error.message));
            return;
        }
        std::unique_ptr<void, decltype(&bm_free)> owner(raw, bm_free);
        if (!raw->count) text->setPlainText("暂无执行记录");
        for (uint64_t i = 0; i < raw->count; ++i) {
            const auto& r = raw->items[i];
            QString timing = r.started ? stamp(r.started) + " → " + stamp(r.time) +
                QString("（%1 秒）").arg(r.time - r.started) : stamp(r.time);
            text->appendPlainText(QString(r.immediate ? "立即备份  " : "自动记录  ") + schedule::result(r.code) + "  " + timing +
                "\n" + QString::fromUtf8(r.message) + "  " + QString::fromUtf8(r.archive) + "\n");
        }
    }
};

class ScheduleProgressDialog final : public QDialog {
public:
    ScheduleProgressDialog(QWidget* parent, QByteArray task) : QDialog(parent), id(task) {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle("备份进度");
        resize(420, 150);
        auto layout = new QVBoxLayout(this);
        label = new QLabel("准备备份…");
        layout->addWidget(label);
        bar = new QProgressBar;
        bar->setRange(0, 0);
        layout->addWidget(bar);
        auto buttons = new QDialogButtonBox;
        cancel = buttons->addButton("取消本次", QDialogButtonBox::RejectRole);
        connect(cancel, &QPushButton::clicked, this, [this] {
            bm_error error{};
            if (bm_schedule_cancel(id.constData(), &error)) label->setText(QString::fromUtf8(error.message));
            else cancel->setEnabled(false);
        });
        connect(buttons->addButton("隐藏", QDialogButtonBox::AcceptRole), &QPushButton::clicked, this, &QDialog::close);
        layout->addWidget(buttons);
    }
    void display(const bm_schedule_config& c) {
        if (!c.running) { close(); return; }
        label->setText(QString("%1 / %2 字节").arg(c.processed).arg(c.total));
        bar->setRange(0, c.total ? 100 : 0);
        if (c.total) bar->setValue(int(100.0 * c.processed / c.total));
    }
    QByteArray id;
private:
    QLabel* label;
    QProgressBar* bar;
    QPushButton* cancel;
};

class ScheduleTableModel final : public QStandardItemModel {
public:
    explicit ScheduleTableModel(bool realtime) {
        if (realtime) {
            setHorizontalHeaderLabels({"任务名称", "状态", "最小间隔", "监测源", "上次结果", "操作"});
            return;
        }
        setHorizontalHeaderLabels({"任务名称", "状态", "周期", "下次执行", "上次结果", "操作"});
    }
    void setTask(int row, const bm_schedule_config& c, bool realtime) {
        QStringList data{QString(c.encrypted ? "🔒 " : "") + QString::fromUtf8(c.name), state(c),
            interval(c.interval_seconds), realtime ? QString::fromUtf8(c.source_root) : stamp(c.next_run), result(c.last_code)};
        for (int col = 0; col < data.size(); ++col) {
            auto cell = index(row, col);
            setData(cell, data[col]);
            QString hint = col == 0 ? QString::fromUtf8(c.source_root) :
                col == 4 ? QString::fromUtf8(c.last_status) : data[col];
            setData(cell, hint, Qt::ToolTipRole);
        }
    }
};
} // namespace schedule

class SchedulePage final : public QWidget {
public:
    SchedulePage(CoreClient& owner, bool desktop, bool monitor = false)
        : client(owner), realtime(monitor), model(monitor) {
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto header = new QHBoxLayout;
        auto title = new QLabel(realtime ? "实时备份" : "定时备份");
        title->setObjectName("heading");
        header->addWidget(title);
        header->addStretch();
        auto add = new QPushButton("＋ 新建任务");
        add->setObjectName(realtime ? "realtimeAdd" : "scheduleAdd");
        add->setProperty("primary", true);
        header->addWidget(add);
        layout->addLayout(header);
        summary = new QLabel;
        summary->setWordWrap(true);
        layout->addWidget(summary);
        table = new QTableView;
        table->setObjectName(realtime ? "realtimeTable" : "scheduleTable");
        table->setModel(&model);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::SingleSelection);
        table->verticalHeader()->hide();
        table->verticalHeader()->setDefaultSectionSize(52);
        table->setShowGrid(false);
        table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        table->horizontalHeader()->setMinimumSectionSize(64);
        table->setColumnWidth(1, 76);
        table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        table->setColumnWidth(3, 160);
        table->setColumnWidth(4, 82);
        table->setColumnWidth(5, 174);
        layout->addWidget(table, 1);
        message = new QLabel;
        message->setTextFormat(Qt::PlainText);
        message->setWordWrap(true);
        layout->addWidget(message);
        if (desktop) {
            auto login = new QCheckBox("登录 Windows 后在后台启动");
            login->setChecked(LoginStartup().enabled());
            layout->addWidget(login);
            connect(login, &QCheckBox::clicked, this, [=](bool on) {
                if (!LoginStartup().setEnabled(on)) {
                    login->setChecked(LoginStartup().enabled());
                    message->setText("登录启动设置保存失败，请检查权限。");
                }
            });
        }
        connect(add, &QPushButton::clicked, this, [this] {
            auto snapshot = list;
            if (snapshot && ScheduleEditDialog(this, nullptr, snapshot->revision, realtime).exec() == QDialog::Accepted)
                message->setText("任务已保存");
            refresh();
        });
        connect(table, &QTableView::doubleClicked, this, [this](QModelIndex cell) {
            if (list && cell.column() != 5) schedule::ScheduleDetailDialog(this, list->items[cell.row()], realtime).exec();
        });
        auto timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this] {
            if (isVisible() || progress || !client.schedulerRunning) refresh();
        });
        timer->start(1000);
        refresh();
    }

    void refresh() {
        if (!isEnabled() || (client.draining() && !client.schedulerRunning)) return;
        bm_error error{};
        if (!client.schedulerRunning) {
            auto code = bm_scheduler_start(&error);
            client.schedulerRunning = !code;
            if (code && code != BM_ERR_BUSY) message->setText(QString::fromUtf8(error.message));
        }
        bm_schedule_list_result* raw{};
        if ((realtime ? bm_realtime_task_list : bm_schedule_list)(&raw, &error)) {
            message->setText(QString::fromUtf8(error.message));
            return;
        }
        list.reset(raw, bm_free);
        int started = 0, running = 0, invalid = 0;
        model.setRowCount(int(raw->count));
        bool tracked = false;
        for (int i = 0; i < model.rowCount(); ++i) {
            const auto& c = raw->items[i];
            started += c.enabled && !c.credential_error && !c.running;
            running += c.running;
            invalid += c.credential_error;
            model.setTask(i, c, realtime);
            if (progress && progress->id == c.task_id) {
                tracked = true;
                progress->display(c);
            }
            auto index = model.index(i, 5);
            auto key = QString("%1-%2-%3-%4-%5").arg(c.task_id).arg(c.running).arg(c.enabled).arg(c.local).arg(c.credential_error);
            auto old = table->indexWidget(index);
            if (old && old->objectName() == key) continue;
            auto actions = new QWidget;
            actions->setObjectName(key);
            auto row = new QHBoxLayout(actions);
            row->setContentsMargins(2, 4, 2, 4);
            auto primary = new QPushButton(c.running ? "进度" : c.credential_error ? "补录" : c.enabled ? "停止" : "启动");
            primary->setObjectName(realtime ? "realtimePrimary" : "schedulePrimary");
            auto more = new QPushButton("更多");
            more->setObjectName(realtime ? "realtimeMore" : "scheduleMore");
            row->addWidget(primary);
            row->addWidget(more);
            connect(primary, &QPushButton::clicked, this, [this, i] { operate(i, false); });
            connect(more, &QPushButton::clicked, this, [this, i] { operate(i, true); });
            table->setIndexWidget(index, actions);
        }
        if (!tracked && progress) progress->close();
        auto text = raw->count ? QString("共 %1 项    已启动 %2    备份中 %3").arg(raw->count).arg(started).arg(running)
                               : QString("暂无任务。点击“新建任务”选择要备份的文件或文件夹。");
        if (invalid) text += QString("    %1 项需补录密码").arg(invalid);
        if (!client.schedulerRunning) text += raw->host_running ? "    由其他进程执行计划" : "    暂无后台进程";
        summary->setText(text);
    }

private:
    void operate(int row, bool menu) {
        using namespace schedule;
        auto snapshot = list;
        if (!snapshot || row < 0 || uint64_t(row) >= snapshot->count) return;
        const auto& c = snapshot->items[row];
        QByteArray id(c.task_id);
        auto rev = snapshot->revision;
        bm_error error{};
        message->clear();
        QString action = c.running ? "查看进度" : c.credential_error ? "编辑" : c.enabled ? "停止" : "启动";
        if (menu) {
            QMenu choices(this);
            choices.addAction("立即备份")->setEnabled(!c.running && !c.credential_error);
            choices.addAction("详情");
            choices.addAction("执行记录");
            choices.addAction("编辑")->setEnabled(!c.running);
            if (c.running) {
                choices.addAction("取消本次")->setEnabled(c.local);
                if (c.enabled) choices.addAction("停止");
            }
            choices.addSeparator();
            choices.addAction("删除")->setEnabled(!c.running);
            auto selected = choices.exec(QCursor::pos());
            if (!selected) return;
            action = selected->text();
        }
        int code = 0;
        if (action == "编辑") {
            if (ScheduleEditDialog(this, &c, rev, realtime).exec() == QDialog::Accepted) message->setText("任务已保存");
        }
        else if (action == "详情") ScheduleDetailDialog(this, c, realtime).exec();
        else if (action == "执行记录") ScheduleHistoryDialog(this, c.task_id).exec();
        else if (action == "删除") {
            if (QMessageBox::question(this, "删除任务", "确认删除任务？已有归档将保留。") != QMessageBox::Yes) return;
            code = bm_schedule_remove(c.task_id, rev, &rev, &error);
        } else if (action == "立即备份") {
            client.scheduleExecute(id, [this](int result, QString reason) {
                message->setText(result ? reason : "备份成功");
                refresh();
            });
        } else if (action == "查看进度") {
            if (!c.local) return message->setText("由其他进程执行，请在执行进程查看进度和取消。");
            if (progress) progress->close();
            progress = new ScheduleProgressDialog(this, id);
            progress->show();
        } else if (action == "取消本次") code = bm_schedule_cancel(c.task_id, &error);
        else {
            bool cancel = false;
            if (c.running) {
                QMessageBox prompt(this);
                prompt.setWindowTitle("停止任务");
                prompt.setText("本次备份正在执行，如何处理？");
                auto finish = prompt.addButton("完成本次后停止", QMessageBox::AcceptRole);
                auto abort = prompt.addButton("取消本次并停止", QMessageBox::DestructiveRole);
                abort->setEnabled(c.local);
                prompt.addButton("返回", QMessageBox::RejectRole);
                prompt.exec();
                cancel = prompt.clickedButton() == abort;
                if (!cancel && prompt.clickedButton() != finish) return;
            }
            code = bm_schedule_set_enabled(c.task_id, action == "启动", rev, &error);
            if (!code && cancel) code = bm_schedule_cancel(c.task_id, &error);
        }
        if (code) message->setText(QString::fromUtf8(error.message));
        refresh();
    }

    CoreClient& client;
    bool realtime;
    schedule::ScheduleTableModel model;
    QTableView* table;
    QLabel *summary, *message;
    std::shared_ptr<bm_schedule_list_result> list;
    QPointer<schedule::ScheduleProgressDialog> progress;
};
