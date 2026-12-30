#pragma once

#include "core_client.h"
#include <QMessageBox>
#include <QPushButton>

enum class CloseChoice { RETURN, BACKGROUND, FINISH, CANCEL };

class CloseDialog final : public QMessageBox {
public:
    CloseDialog(QWidget* parent, const CloseState& state, bool backgroundAvailable) : QMessageBox(parent) {
        setWindowTitle("关闭 BackupMaster");
        setTextFormat(Qt::PlainText);
        setText(state.executing ? "当前任务正在执行" : "自动备份仍在运行");
        QStringList details;
        if (!state.error.isEmpty()) {
            setText("无法确认自动任务状态");
            details << state.error;
        } else if (state.enabledTasks) {
            details << QString("已启动的自动任务：%1 个").arg(state.enabledTasks);
        }
        if (state.automatic()) details << "退出后本程序将停止自动备份，保留自动任务设置。";
        if (state.executing) details << "取消后将等待文件清理或回滚完成。";
        setInformativeText(details.join('\n'));
        if (backgroundAvailable) background = addButton("后台运行", ActionRole);
        finish = addButton(state.executing ? "完成本次任务后退出" : "退出程序", AcceptRole);
        if (state.executing) cancel = addButton("取消当前任务并退出", DestructiveRole);
        auto back = addButton(state.executing ? "返回" : "取消", RejectRole);
        setDefaultButton(back);
        setEscapeButton(back);
    }

    CloseChoice choose() {
        exec();
        auto button = clickedButton();
        if (button && button == background) return CloseChoice::BACKGROUND;
        if (button == finish) return CloseChoice::FINISH;
        if (button && button == cancel) return CloseChoice::CANCEL;
        return CloseChoice::RETURN;
    }
private:
    QPushButton *background{}, *finish{}, *cancel{};
};
