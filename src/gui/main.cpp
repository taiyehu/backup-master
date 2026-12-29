#include "main_window.h"
#include <QApplication>
#include <QTimer>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    MainWindow window;
    if (app.arguments().contains("--smoke-test")) {
        window.setAttribute(Qt::WA_DontShowOnScreen);
        QTimer::singleShot(0, &app, &QApplication::quit);
    }
    window.show();
    return app.exec();
}
