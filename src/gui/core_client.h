#pragma once

#include <backup/core.h>
#include <QThread>
#include <functional>
#include <memory>
#include <vector>

struct TaskOptions {
    int policy{}, compression{}, metadata{};
    QByteArray password;
    std::vector<std::pair<QByteArray, QByteArray>> filters;
    void clearPassword() noexcept;
    ~TaskOptions() { clearPassword(); }
};
using OptionsPtr = std::shared_ptr<TaskOptions>;

struct CloseState {
    int enabledTasks{};
    bool executing{};
    QString error;

    bool automatic() const { return enabledTasks || !error.isEmpty(); }
};

class CoreClient final : public QObject {
    Q_OBJECT
public:
    ~CoreClient() override;
    void runBackup(QString sourceRoot, QString archivePath, OptionsPtr options);
    void runRestore(QString archivePath, QString destDir, OptionsPtr options);
#ifndef BM_DISABLE_VERIFY
    void runVerify(QString archivePath, OptionsPtr options);
#endif
    void cancelCurrent();
    void scheduleExecute(QByteArray id, std::function<void(int, QString)> done);
    CloseState closeState() const;
    void cancelScheduled();
    void shutdown();
    bool draining() const { return stopWorker || scheduleWorker; }
    bool schedulerRunning{};
    bool busy() const { return worker != nullptr; }

signals:
    void backgroundFinished();
    void shutdownFailed(QString reason);
    void progress(int phase, int percent, QString path);
    void taskFinished(int code, QString message, QString archive);

private:
    enum class Operation { Backup, Restore, Verify };
    void start(Operation operation, QString first, QString second, OptionsPtr options);
    static void onProgress(const bm_progress* info, void* context);
    bm_cancel_t token{};
    QThread* worker{};
    QThread* scheduleWorker{};
    QThread* stopWorker{};
    QByteArray immediateId;
};
