#pragma once

#include "core_client.h"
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

enum class Selection { DIRECTORY, OPEN, SAVE, SOURCE };

inline QLineEdit* pathField(QFormLayout* form, QString label, QString hint, QString id, Selection mode) {
    auto row = new QHBoxLayout;
    auto field = new QLineEdit;
    field->setPlaceholderText(hint);
    field->setObjectName(id);
    field->setClearButtonEnabled(true);
    auto browse = new QPushButton("浏览…");
    row->addWidget(field);
    if (mode == Selection::SOURCE) {
        auto file = new QPushButton("文件…");
        file->setObjectName("chooseFile");
        browse->setText("文件夹…");
        browse->setObjectName("chooseFolder");
        row->addWidget(file);
        QObject::connect(file, &QPushButton::clicked, field, [=] {
            auto path = QFileDialog::getOpenFileName(field, "选择备份文件", field->text(), {},
                                                     nullptr, QFileDialog::DontResolveSymlinks);
            if (!path.isEmpty()) field->setText(QDir::toNativeSeparators(path));
        });
    }
    row->addWidget(browse);
    form->addRow(label, row);
    QObject::connect(browse, &QPushButton::clicked, field, [=] {
        QString path;
        const QString filter = "备份归档 (*.bkm)";
        if (mode == Selection::DIRECTORY || mode == Selection::SOURCE) {
            path = QFileDialog::getExistingDirectory(field, label, field->text(),
                QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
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

inline QLineEdit* passwordBox(const char* id, const QString& hint) {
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
