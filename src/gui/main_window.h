#pragma once

#include "core_client.h"
#include <QMainWindow>

class TrayController;
class CloseDialog;
class QTimer;

class MainWindow final : public QMainWindow {
public:
    explicit MainWindow(bool desktop = true);
    bool background();
    void requestExit();
    void endSession();
protected:
    void closeEvent(QCloseEvent* event) override;
private:
    CoreClient client;
    TrayController* tray{};
    bool confirmExit();
    CloseDialog* prompt{};
    QTimer* cancelTimer{};
    bool exiting{}, explicitExit{}, endingSession{};
};
