#include "adapter.h"
#include "runtime.h"
#include "core/operations/verify/verify_service.h"

int32_t __cdecl bm_verify_execute(const bm_verify_options* options, bm_verify_result* result,
        bm_progress_fn callback, void* userData, bm_cancel_t cancel, bm_error* error) {
    using namespace bm;
    using namespace bm::api;
    if (!result || result->struct_size < sizeof(uint32_t)) {
        return setError(error, BM_ERR_INVALID_ARG, "验证结果结构无效");
    }
    bm_error detail{};
    bm_verify_result out{};
    auto code = invoke(&detail, [&] {
        auto file = readField<const char*>(options, offsetof(bm_verify_options, archive_path), nullptr);
        if (!file || !*file) throw Error(ErrorCode::INVALID_ARG, "请指定归档文件");
        auto password = readField<const char*>(options, offsetof(bm_verify_options, password), nullptr);
        CancelToken local;
        auto progress = makeProgress(callback, userData);
        try {
            VerifyService service(CoreRuntime::instance().archives);
            auto report = service.verify({file, password ? password : ""}, progress, cancel ? cancel->token : local);
            out.entry_count = report.scanned.entryCount;
            out.compression = static_cast<int32_t>(report.info.compression);
            out.encrypted = report.info.cipher != CipherAlgo::NONE;
            out.valid = 1;
        } catch (const Error& failure) {
            if (failure.code() != ErrorCode::PASSWORD && failure.object() != file &&
                (failure.code() == ErrorCode::INTEGRITY || failure.code() == ErrorCode::FORMAT)) {
                appendUtf8(out.failed_entry, sizeof(out.failed_entry), failure.object());
            }
            throw;
        }
    });
    if (error) *error = detail;
    appendUtf8(out.reason, sizeof(out.reason), detail.message);
    writeField(result, offsetof(bm_verify_result, valid), out.valid);
    writeField(result, offsetof(bm_verify_result, entry_count), out.entry_count);
    writeField(result, offsetof(bm_verify_result, compression), out.compression);
    writeField(result, offsetof(bm_verify_result, encrypted), out.encrypted);
    writeField(result, offsetof(bm_verify_result, failed_entry), out.failed_entry);
    writeField(result, offsetof(bm_verify_result, reason), out.reason);
    return code;
}
