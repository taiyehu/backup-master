#pragma once

#include <QApplication>
#include <QMenu>
#include <QSettings>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QDir>
#include <QWidget>
#include <functional>

class TrayController final : public QObject {
public:
    explicit TrayController(QWidget* window, std::function<void(bool)> tasks, std::function<void()> quit)
        : QObject(window), owner(window) {
        if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
        auto menu = new QMenu(window);
        menu->addAction("打开 BackupMaster", this, [this] { restore(); });
        menu->addAction("查看定时任务", this, [this, tasks] { restore(); tasks(false); });
        menu->addAction("查看实时任务", this, [this, tasks] { restore(); tasks(true); });
        menu->addSeparator();
        menu->addAction("退出", this, quit);
        tray = new QSystemTrayIcon(window->style()->standardIcon(QStyle::SP_DriveHDIcon), this);
        tray->setToolTip("BackupMaster");
        tray->setContextMenu(menu);
        connect(tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason why) {
            if (why == QSystemTrayIcon::DoubleClick) restore();
        });
        tray->show();
    }
    bool available() const {
        return tray && tray->isVisible() && QSystemTrayIcon::isSystemTrayAvailable();
    }
    bool hideWindow(bool notify) {
        if (!available()) return false;
        owner->hide();
        if (notify && !notified) {
            notified = true;
            tray->showMessage("BackupMaster", "已在后台运行，双击托盘图标可恢复窗口。");
        }
        return true;
    }
    void restore() {
        owner->showNormal();
        owner->raise();
        owner->activateWindow();
    }
private:
    QWidget* owner;
    QSystemTrayIcon* tray{};
    bool notified{};
};

class LoginStartup {
public:
    explicit LoginStartup(const QString& isolatedFile = {})
        : settings(isolatedFile.isEmpty() ? QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run") : isolatedFile,
                   isolatedFile.isEmpty() ? QSettings::NativeFormat : QSettings::IniFormat) {}
    bool enabled() const { return settings.value("BackupMaster").toString() == command(); }
    bool setEnabled(bool on) {
        if (on) settings.setValue("BackupMaster", command());
        else settings.remove("BackupMaster");
        settings.sync();
        return settings.status() == QSettings::NoError && enabled() == on;
    }
private:
    static QString command() {
        return "\"" + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" --background";
    }
    QSettings settings;
};
