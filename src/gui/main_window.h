#pragma once

#include "core_client.h"
#include <QMainWindow>

class MainWindow final : public QMainWindow {
public:
    MainWindow();
protected:
    void closeEvent(QCloseEvent* event) override;
private:
    CoreClient client;
    bool exiting{};
};
