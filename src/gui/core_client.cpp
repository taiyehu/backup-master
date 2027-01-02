#include "core_client.h"
#include <QDateTime>
#include <memory>
#include <windows.h>

void TaskOptions::clearPassword() noexcept {
    if (!password.isEmpty()) SecureZeroMemory(password.data(), size_t(password.size()));
    password.clear();
}

CoreClient::~CoreClient() {
    if (worker) {
        cancelCurrent();
        worker->wait();
        delete worker;
    }
    for (auto pending : {stopWorker, scheduleWorker}) {
        if (pending) {
            pending->wait();
            delete pending;
        }
    }
    if (schedulerRunning) bm_scheduler_stop(nullptr);
    bm_cancel_destroy(token);
}

void CoreClient::scheduleExecute(QByteArray id, std::function<void(int, QString)> done) {
    if (scheduleWorker || stopWorker) {
        done(BM_ERR_BUSY, "任务忙碌，请稍后重试");
        return;
    }
    auto error = std::make_shared<bm_error>();
    immediateId = id;
    scheduleWorker = QThread::create([id, error] {
        error->code = bm_schedule_execute(id.constData(), error.get());
    });
    connect(scheduleWorker, &QThread::finished, this, [this, error, done = std::move(done)] {
        scheduleWorker->wait();
        delete scheduleWorker;
        scheduleWorker = nullptr;
        immediateId.clear();
        done(error->code, QString::fromUtf8(error->message));
        emit backgroundFinished();
    }, Qt::QueuedConnection);
    scheduleWorker->start();
}

CloseState CoreClient::closeState() const {
    CloseState state;
    state.executing = token || scheduleWorker;
    if (!schedulerRunning) return state;
    bm_schedule_list_result* raw{};
    bm_error error{};
    if (bm_automation_list(&raw, &error)) {
        state.error = QString::fromUtf8(error.message);
        if (state.error.isEmpty()) state.error = "无法读取自动任务";
        return state;
    }
    std::unique_ptr<void, decltype(&bm_free)> owner(raw, bm_free);
    for (uint64_t i = 0; i < raw->count; ++i) {
        const auto& task = raw->items[i];
        if (task.enabled && !task.credential_error) ++state.enabledTasks;
        if (task.local && task.running) state.executing = true;
    }
    return state;
}

void CoreClient::cancelScheduled() {
    if (!immediateId.isEmpty()) bm_schedule_cancel(immediateId.constData(), nullptr);
    if (!schedulerRunning) return;
    bm_schedule_list_result* raw{};
    if (bm_automation_list(&raw, nullptr)) return;
    std::unique_ptr<void, decltype(&bm_free)> owner(raw, bm_free);
    for (uint64_t i = 0; i < raw->count; ++i) {
        const auto& task = raw->items[i];
        if (task.local && task.running) bm_schedule_cancel(task.task_id, nullptr);
    }
}

void CoreClient::shutdown() {
    if (!schedulerRunning || stopWorker) return;
    auto error = std::make_shared<bm_error>();
    stopWorker = QThread::create([error] { error->code = bm_scheduler_stop(error.get()); });
    connect(stopWorker, &QThread::finished, this, [this, error] {
        stopWorker->wait();
        delete stopWorker;
        stopWorker = nullptr;
        if (error->code) {
            emit shutdownFailed(QString::fromUtf8(error->message));
            return;
        }
        schedulerRunning = false;
        emit backgroundFinished();
    }, Qt::QueuedConnection);
    stopWorker->start();
}

void CoreClient::cancelCurrent() {
    bm_cancel_request(token);
}

void CoreClient::onProgress(const bm_progress* info, void* context) {
    try {
        auto self = static_cast<CoreClient*>(context);
        int percent = info->total_bytes ? int(info->processed_bytes * 100.0 / info->total_bytes) : -1;
        emit self->progress(info->phase, percent, QString::fromUtf8(info->current_path));
    } catch (...) {
        static_cast<CoreClient*>(context)->cancelCurrent();
    }
}

void CoreClient::runBackup(QString sourceRoot, QString archivePath, OptionsPtr options) {
    start(Operation::Backup, sourceRoot, archivePath, options);
}

void CoreClient::runRestore(QString archivePath, QString destDir, OptionsPtr options) {
    start(Operation::Restore, archivePath, destDir, options);
}

#ifndef BM_DISABLE_VERIFY
void CoreClient::runVerify(QString archivePath, OptionsPtr options) {
    start(Operation::Verify, archivePath, {}, options);
}
#endif

void CoreClient::start(Operation operation, QString first, QString second, OptionsPtr settings) {
    if (busy()) return;
    token = bm_cancel_create();
    if (!token) {
        emit taskFinished(BM_ERR_INTERNAL, "无法创建取消句柄，请重试。", {});
        return;
    }
    struct Result {
        int code = BM_ERR_INTERNAL;
        QString message, archive;
    };
    auto result = std::make_shared<Result>();
    worker = QThread::create([this, operation, a = first.toUtf8(), b = second.toUtf8(), settings, result] {
        bm_error error{};
        try {
#ifndef BM_DISABLE_VERIFY
            if (operation == Operation::Verify) {
                bm_verify_options options{sizeof(options), a.constData(), settings->password.constData()};
                bm_verify_result report{sizeof(report)};
                result->code = bm_verify_execute(&options, &report, onProgress, this, token, &error);
                if (!result->code) {
                    const QStringList names{"无", "RLE", "Huffman", "LZ77"};
                    result->message = QString("验证成功，归档有效，共 %1 项。压缩算法 %2，%3。")
                        .arg(report.entry_count).arg(names.value(report.compression))
                        .arg(report.encrypted ? "已加密" : "未加密");
                }
            } else
#endif
            if (operation == Operation::Backup) {
                bm_backup_options options{sizeof(options), a.constData(), b.constData(), settings->policy};
                std::vector<bm_filter> filters;
                for (auto& pair : settings->filters) filters.push_back({pair.first.constData(), pair.second.constData()});
                options.filters = filters.data();
                options.filter_count = uint32_t(filters.size());
                options.compression = settings->compression;
                if (!settings->password.isEmpty()) options.password = settings->password.constData();
                bm_backup_result saved{};
                saved.struct_size = sizeof(saved);
                result->code = bm_backup_execute(&options, &saved, onProgress, this, token, &error);
                std::unique_ptr<void, decltype(&bm_free)> warning(saved.warnings, bm_free);
                std::unique_ptr<void, decltype(&bm_free)> owner(saved.archive_path, bm_free);
                if (!result->code) {
                    result->archive = QString::fromUtf8(saved.archive_path);
                    result->message = QString("备份成功，共 %1 项，%2 字节。\n%3")
                        .arg(saved.entry_count).arg(saved.data_bytes).arg(result->archive);
                    if (saved.warnings) result->message += "\n备份警告：\n" + QString::fromUtf8(saved.warnings);
                }
            } else {
                bm_restore_options options{sizeof(options), a.constData(), b.constData()};
                options.metadata_mode = settings->metadata;
                if (!settings->password.isEmpty()) options.password = settings->password.constData();
                bm_restore_result restored{};
                restored.struct_size = sizeof(restored);
                result->code = bm_restore_execute(&options, &restored, onProgress, this, token, &error);
                std::unique_ptr<void, decltype(&bm_free)> owner(restored.rollback, bm_free);
                std::unique_ptr<void, decltype(&bm_free)> actual(restored.actual_path, bm_free);
                if (!result->code) {
                    result->message = QString("还原成功，共 %1 个文件、%2 个目录。\n%3")
                        .arg(restored.file_count).arg(restored.directory_count).arg(QString::fromUtf8(restored.actual_path));
                }
                std::unique_ptr<void, decltype(&bm_free)> warnings(restored.warnings, bm_free);
                if (restored.warnings) {
                    for (uint64_t i = 0; i < restored.warnings->count; ++i) {
                        auto& item = restored.warnings->items[i];
                        result->message += QString("\n还原警告 %1：%2").arg(QString::fromUtf8(item.path),
                                                                          QString::fromUtf8(item.reason));
                    }
                }
                if (restored.rollback) {
                    for (uint64_t i = 0; i < restored.rollback->count; ++i) {
                        auto& item = restored.rollback->items[i];
                        result->message += QString("\n残留 %1：%2").arg(QString::fromUtf8(item.path),
                                                                      QString::fromUtf8(item.reason));
                    }
                }
            }
            if (result->code) {
                result->message.prepend(QString::fromUtf8(error.message));
                if (result->code == BM_ERR_IO || result->code == BM_ERR_NOT_FOUND) {
                    result->message += "\n请检查路径、文件状态与访问权限后重试。";
                }
            }
        } catch (...) {
            result->code = BM_ERR_INTERNAL;
            result->message = "无法显示任务结果，请检查目标目录。";
        }
        settings->clearPassword();
    });
    connect(worker, &QThread::finished, this, [this, result] {
        worker->wait();
        delete worker;
        worker = nullptr;
        bm_cancel_destroy(token);
        token = nullptr;
        emit taskFinished(result->code, result->message, result->archive);
    }, Qt::QueuedConnection);
    worker->start();
}
