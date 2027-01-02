#pragma once

#include "core_client.h"
#include <QCloseEvent>
#include <QMap>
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
#include <algorithm>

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
    using Values = std::vector<std::pair<QByteArray, QByteArray>>;
    QComboBox* ownerMode = new QComboBox;
    QLineEdit* owner = new QLineEdit;
    QPlainTextEdit* patterns = new QPlainTextEdit;
    QLabel* unsupported = new QLabel;
    Values legacy;
    QList<QCheckBox*> types;

    struct Bound {
        QCheckBox* enabled;
        QDateTimeEdit* time;
        QLineEdit* size;
        QComboBox* unit;
    };
    QList<Bound> bounds;

public:
    explicit FilterDialog(QWidget* parent, QLineEdit* source = nullptr) : QDialog(parent) {
        setWindowTitle("筛选备份条目");
        auto form = new QFormLayout(this);
        form->addRow(new QLabel("路径相对源目录，每行一个。排除优先，未设置的条件不限。"));
        auto paths = [&](QString key, QString label) {
            auto row = new QHBoxLayout;
            auto list = new QPlainTextEdit;
            list->setObjectName(key);
            list->setFixedHeight(76);
            list->setPlaceholderText("输入相对路径，或从右侧选择");
            row->addWidget(list);
            auto buttons = new QVBoxLayout;
            row->addLayout(buttons);
            for (bool folder : {false, true}) {
                auto add = new QPushButton(folder ? "文件夹…" : "文件…");
                buttons->addWidget(add);
                connect(add, &QPushButton::clicked, this, [=] {
                    if (!source || !QFileInfo(source->text()).isDir()) {
                        QMessageBox::warning(this, "筛选路径", "请先选择备份源目录。");
                        return;
                    }
                    auto root = source->text();
                    auto path = folder ? QFileDialog::getExistingDirectory(this, label, root,
                        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks) :
                        QFileDialog::getOpenFileName(this, label, root, {}, nullptr, QFileDialog::DontResolveSymlinks);
                    if (path.isEmpty()) return;
                    auto relative = QDir(root).relativeFilePath(path);
                    if (QDir::isAbsolutePath(relative) || relative == "." || relative == ".." || relative.startsWith("../"))
                        QMessageBox::warning(this, "筛选路径", "请选择源目录内部的条目。");
                    else list->appendPlainText(QDir::toNativeSeparators(relative));
                });
            }
            form->addRow(label, row);
        };
        paths("include-path", "包含路径");
        paths("exclude-path", "排除路径");
        patterns->setObjectName("name");
        patterns->setFixedHeight(54);
        patterns->setPlaceholderText("每行一个，例如 *.txt 或 报告?.pdf");
        form->addRow("名称", patterns);
        auto checks = new QHBoxLayout;
        const QMap<QByteArray, QString> labels{{"file","普通文件"},{"dir","目录"},{"symlink","符号链接"},
                                               {"hardlink","硬链接"},{"junction","目录联接"}};
        for (const auto& key : QByteArray(bm_supported_file_types()).split('|')) {
            auto box = new QCheckBox(labels.value(key));
            box->setObjectName(QString::fromUtf8(key));
            checks->addWidget(box);
            types.append(box);
        }
        form->addRow("文件类型", checks);
        unsupported->hide();
        form->addRow(unsupported);
        for (bool time : {true, false}) {
            auto row = new QHBoxLayout;
            for (bool lower : {true, false}) {
                Bound b{};
                b.enabled = new QCheckBox(lower ? "从" : "至");
                b.enabled->setObjectName(time ? (lower ? "after" : "before") : (lower ? "min-size" : "max-size"));
                row->addWidget(b.enabled);
                if (time) {
                    b.time = new QDateTimeEdit(QDateTime::currentDateTime());
                    b.time->setCalendarPopup(true);
                    b.time->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
                    row->addWidget(b.time);
                    b.time->setEnabled(false);
                    connect(b.enabled, &QCheckBox::toggled, b.time, &QWidget::setEnabled);
                } else {
                    b.size = new QLineEdit;
                    b.size->setObjectName(b.enabled->objectName() + "-value");
                    b.size->setPlaceholderText("非负整数");
                    b.unit = new QComboBox;
                    b.unit->setObjectName(b.enabled->objectName() + "-unit");
                    b.unit->addItems({"B","KiB","MiB","GiB","TiB"});
                    row->addWidget(b.size);
                    row->addWidget(b.unit);
                    for (QWidget* widget : QList<QWidget*>{b.size, b.unit}) {
                        widget->setEnabled(false);
                        connect(b.enabled, &QCheckBox::toggled, widget, &QWidget::setEnabled);
                    }
                }
                bounds.append(b);
            }
            form->addRow(time ? "本地修改时间" : "文件大小", row);
        }
        auto user = new QHBoxLayout;
        ownerMode->setObjectName("ownerMode");
        ownerMode->addItems({"不限","当前用户","指定 Windows 账户","指定 SID"});
        owner->setObjectName("owner");
        owner->setPlaceholderText("多个值用分号分隔");
        owner->setEnabled(false);
        connect(ownerMode, &QComboBox::currentIndexChanged, owner, [this](int i) { owner->setEnabled(i >= 2); });
        user->addWidget(ownerMode);
        user->addWidget(owner);
        form->addRow("属主", user);
        auto buttons = new QDialogButtonBox;
        connect(buttons->addButton("重置", QDialogButtonBox::ResetRole), &QPushButton::clicked, this, [this] { load({}); });
        connect(buttons->addButton("应用", QDialogButtonBox::AcceptRole), &QPushButton::clicked, this, [this] {
            TaskOptions options;
            if (!collect(options)) {
                QMessageBox::warning(this, "筛选条件", "请检查大小、时间范围和属主，旧类型需重置后重新选择。");
                return;
            }
            accept();
        });
        connect(buttons->addButton("取消", QDialogButtonBox::RejectRole), &QPushButton::clicked, this, &QDialog::reject);
        form->addRow(buttons);
    }

    void load(const Values& values) {
        for (auto list : findChildren<QPlainTextEdit*>()) list->clear();
        for (auto box : findChildren<QCheckBox*>()) box->setChecked(false);
        for (auto& b : bounds) if (b.size) {
            b.size->clear();
            b.unit->setCurrentIndex(0);
        }
        patterns->clear();
        owner->clear();
        ownerMode->setCurrentIndex(0);
        legacy.clear();
        QStringList users;
        for (const auto& field : values) {
            auto key = QString::fromUtf8(field.first);
            auto value = QString::fromUtf8(field.second);
            if (key == "type") {
                auto box = findChild<QCheckBox*>(value);
                if (types.contains(box)) box->setChecked(true);
                else legacy.push_back(field);
            } else if (auto list = findChild<QPlainTextEdit*>(key)) {
                list->appendPlainText(value);
            } else if (key == "owner") {
                users << value;
            } else for (auto& b : bounds) if (b.enabled->objectName() == key) {
                b.enabled->setChecked(true);
                if (b.time) b.time->setDateTime(QDateTime::fromString(value + "Z", Qt::ISODate).toLocalTime());
                else b.size->setText(value);
            }
        }
        if (users.size() == 1 && users.front() == "@current") {
            ownerMode->setCurrentIndex(1);
        } else if (!users.empty()) {
            // CLI 可组合账户、SID 和当前用户，编辑时不能只保留最后一项。
            const bool onlySids = std::all_of(users.begin(), users.end(), [](const auto& u) {
                return u.startsWith("S-");
            });
            ownerMode->setCurrentIndex(onlySids ? 3 : 2);
            owner->setText(users.join(';'));
        }
        unsupported->setText("旧文件类型已停止支持。请重置并重新选择筛选条件。");
        unsupported->setVisible(!legacy.empty());
    }

    bool collect(TaskOptions& settings) const {
        auto& values = settings.filters;
        values.insert(values.end(), legacy.begin(), legacy.end());
        for (auto list : findChildren<QPlainTextEdit*>())
            for (const auto& item : list->toPlainText().split('\n', Qt::SkipEmptyParts))
                values.emplace_back(list->objectName().toUtf8(), item.toUtf8());
        for (auto box : types) if (box->isChecked()) values.emplace_back("type", box->objectName().toUtf8());
        quint64 minSize = 0;
        for (const auto& b : bounds) if (b.enabled->isChecked()) {
            auto key = b.enabled->objectName().toUtf8();
            if (b.time) {
                values.emplace_back(key, b.time->dateTime().toUTC().toString("yyyy-MM-dd'T'HH:mm:ss").toUtf8());
            } else {
                bool ok{};
                auto size = b.size->text().toULongLong(&ok);
                auto shift = b.unit->currentIndex() * 10;
                if (!ok || size > (UINT64_MAX >> shift)) return false;
                size <<= shift;
                if (key == "min-size") minSize = size;
                else if (size < minSize) return false;
                values.emplace_back(key, QByteArray::number(size));
            }
        }
        if (ownerMode->currentIndex() == 1) values.emplace_back("owner", "@current");
        if (ownerMode->currentIndex() >= 2) {
            auto users = owner->text().split(';');
            for (const auto& item : users) {
                if (item.trimmed().isEmpty() || (ownerMode->currentIndex() == 3 && !item.trimmed().startsWith("S-")))
                    return false;
                values.emplace_back("owner", item.trimmed().toUtf8());
            }
        }
        return legacy.empty() && (!bounds[0].enabled->isChecked() || !bounds[1].enabled->isChecked() ||
            bounds[0].time->dateTime() <= bounds[1].time->dateTime());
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
