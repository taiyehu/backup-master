#include "adapter.h"
#include "filters.h"
#include "runtime.h"
#include "core/operations/backup/backup_service.h"
#include "core/operations/restore/restore_service.h"

namespace bm::api {
namespace {

template<class Options>
const char* path(const Options* input, size_t offset) {
    auto value = readField<const char*>(input, offset, nullptr);
    if (!value || !*value) throw Error(ErrorCode::INVALID_ARG, "请填写完整路径");
    return value;
}

void exportReport(const RollbackReport& report, bm_restore_result* result,
                  size_t offset) {
    if (report.empty() || !hasField(result, offset,
                                     sizeof(bm_rollback_report*))) return;
    size_t bytes = sizeof(bm_rollback_report) + report.size() * sizeof(bm_residual_item);
    for (auto& item : report) bytes += item.path.size() + item.reason.size() + 2;
    auto block = allocateResult(bytes);
    auto out = new (block.get()) bm_rollback_report{};
    out->struct_size = sizeof(*out);
    out->count = report.size();
    auto items = reinterpret_cast<bm_residual_item*>(out + 1);
    out->items = items;
    auto cursor = reinterpret_cast<char*>(items + report.size());
    auto copy = [&](const std::string& text) {
        char* start = cursor;
        std::memcpy(cursor, text.c_str(), text.size() + 1);
        cursor += text.size() + 1;
        return start;
    };
    for (auto& item : report) {
        new (items++) bm_residual_item{copy(item.path), copy(item.reason)};
    }
    writeField(result, offset, out);
    block.release();
}

} // namespace
} // namespace bm::api

const char* __cdecl bm_supported_file_types(void) {
    return "file|dir|symlink|hardlink|junction";
}

int32_t __cdecl bm_backup_execute(const bm_backup_options* options, bm_backup_result* result,
        bm_progress_fn callback, void* userData, bm_cancel_t cancel, bm_error* error) {
    using namespace bm;
    using namespace bm::api;
    return invoke(error, [&] {
        if (!result || result->struct_size < sizeof(uint32_t)) {
            throw Error(ErrorCode::INVALID_ARG, "备份结果结构无效");
        }
        auto source = path(options, offsetof(bm_backup_options, source_root));
        auto target = path(options, offsetof(bm_backup_options, archive_path));
        auto policy = readField<int32_t>(options, offsetof(bm_backup_options, overwrite), BM_OVERWRITE_UNIQUE);
        if (policy < BM_OVERWRITE_UNIQUE || policy > BM_OVERWRITE_FAIL) {
            throw Error(ErrorCode::INVALID_ARG, "覆盖策略无效");
        }
        // 在归档提交前预留 Windows 长路径所需的 UTF-8 空间。
        constexpr size_t capacity = 32768 * 3 + 1;
        bool wantsPath = hasField(result, offsetof(bm_backup_result, archive_path), sizeof(char*));
        auto block = wantsPath ? allocateResult(capacity) : ResultBlock(nullptr, &bm_free);
        CancelToken local;
        auto progress = makeProgress(callback, userData);
        BackupOptions input{source, target, OverwritePolicy(policy)};
        auto password = readField<const char*>(options, offsetof(bm_backup_options, password), nullptr);
        auto algo = readField<int32_t>(options, offsetof(bm_backup_options, compression), 0);
        if (algo < BM_NONE || algo > BM_LZ77 || (password && !*password)) {
            throw Error(ErrorCode::INVALID_ARG, "压缩算法无效或密码为空");
        }
        input.archive.compression = CompressionAlgo(algo);
        if (password) {
            input.archive.cipher = CipherAlgo::AES_256_CBC;
            input.archive.password = password;
        }
        input.filter = parseFilters(readField<const bm_filter*>(options, offsetof(bm_backup_options, filters), nullptr),
                                    readField<uint32_t>(options, offsetof(bm_backup_options, filter_count), 0));
        ResultBlock warnings(nullptr, &bm_free);
        if (hasField(result, offsetof(bm_backup_result, warnings), sizeof(char*))) {
            input.reportWarnings = [&](const std::string& text) {
                warnings = allocateResult(text.size() + 1);
                std::memcpy(warnings.get(), text.c_str(), text.size() + 1);
            };
        }
        auto saved = CoreRuntime::instance().backups.backup(input, progress, cancel ? cancel->token : local);
        if (wantsPath) {
            appendUtf8(static_cast<char*>(block.get()), capacity, saved.archivePath);
            result->archive_path = static_cast<char*>(block.release());
        }
        writeField(result, offsetof(bm_backup_result, warnings), static_cast<char*>(warnings.release()));
        writeField(result, offsetof(bm_backup_result, entry_count), saved.entryCount);
        writeField(result, offsetof(bm_backup_result, data_bytes), saved.dataBytes);
    });
}

int32_t __cdecl bm_restore_execute(const bm_restore_options* options, bm_restore_result* result,
        bm_progress_fn callback, void* userData, bm_cancel_t cancel, bm_error* error) {
    using namespace bm;
    using namespace bm::api;
    return invoke(error, [&] {
        if (!result || result->struct_size < sizeof(uint32_t)) {
            throw Error(ErrorCode::INVALID_ARG, "还原结果结构无效");
        }
        auto archive = path(options, offsetof(bm_restore_options, archive_path));
        auto dest = path(options, offsetof(bm_restore_options, dest_dir));
        CancelToken local;
        auto progress = makeProgress(callback, userData);
        constexpr size_t capacity = 32768 * 3 + 1;
        bool wantsPath = hasField(result, offsetof(bm_restore_result, actual_path), sizeof(char*));
        auto block = wantsPath ? allocateResult(capacity) : ResultBlock(nullptr, &bm_free);
        RestoreService service(CoreRuntime::instance().archives);
        try {
            auto password = readField<const char*>(options, offsetof(bm_restore_options, password), nullptr);
            auto mode = readField<int32_t>(options, offsetof(bm_restore_options, metadata_mode), 0);
            if (mode < 0 || mode > BM_METADATA_STRICT) throw Error(ErrorCode::INVALID_ARG, "元数据模式无效");
            RestoreOptions input{archive, dest, MetadataMode(mode), password ? password : ""};
            auto restored = service.restore(input, progress, cancel ? cancel->token : local);
            if (wantsPath) {
                appendUtf8(static_cast<char*>(block.get()), capacity, restored.actualPath);
                result->actual_path = static_cast<char*>(block.release());
            }
            exportReport(restored.warnings, result, offsetof(bm_restore_result, warnings));
            writeField(result, offsetof(bm_restore_result, file_count), restored.files);
            writeField(result, offsetof(bm_restore_result, directory_count), restored.directories);
            writeField(result, offsetof(bm_restore_result, link_count), restored.links);
        } catch (...) {
            // 报告分配失败也不能覆盖触发回滚的原始异常。
            try { exportReport(service.rollbackReport(), result, offsetof(bm_restore_result, rollback)); } catch (...) {}
            throw;
        }
    });
}
