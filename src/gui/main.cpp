#include "main_window.h"
#include <QApplication>
#include <QTimer>
#include <QSessionManager>
#include <QTemporaryDir>
#include <memory>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    // 主窗口构造时即加载自动任务，冒烟检查必须先隔离当前用户配置。
    std::unique_ptr<QTemporaryDir> isolated;
    if (app.arguments().contains("--smoke-test")) {
        isolated = std::make_unique<QTemporaryDir>();
        if (!isolated->isValid() || !qputenv("LOCALAPPDATA", isolated->path().toLocal8Bit())) return 1;
    }
    MainWindow window(!isolated);
    QObject::connect(&app, &QGuiApplication::commitDataRequest, &window,
        [&window](QSessionManager&) { window.endSession(); }, Qt::DirectConnection);
    if (isolated) {
        window.setAttribute(Qt::WA_DontShowOnScreen);
        QTimer::singleShot(0, &app, &QApplication::quit);
    }
    if (!app.arguments().contains("--background") || !window.background()) window.show();
    return app.exec();
}
