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
    void runManagement(std::function<int(bm_error&)> work, std::function<void(int, QString)> done);
    void shutdown();
    void readHistory(std::function<void(QString)> done);
    bool draining() const { return historyWorker || stopWorker; }
    bool managing() const { return worker && !token; }
    static void onRealtimeProgress(const bm_progress* info, void* context);
    uint64_t realtimeId{};
    bool schedulerRunning{};
    bool busy() const { return worker != nullptr; }

signals:
    void managementBusy(bool active);
    void backgroundFinished();
    void shutdownFailed(QString reason);
    void realtimeProgress(QString text);
    void progress(int phase, int percent, QString path);
    void taskFinished(int code, QString message, QString archive);

private:
    enum class Operation { Backup, Restore, Verify };
    void start(Operation operation, QString first, QString second, OptionsPtr options);
    static void onProgress(const bm_progress* info, void* context);
    bm_cancel_t token{};
    QThread* worker{};
    QThread* historyWorker{};
    QThread* stopWorker{};
};
