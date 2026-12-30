#include "verify_service.h"

namespace bm {

VerifyReport VerifyService::verify(const VerifyOptions& options, ProgressReporter& progress,
                                    const CancelToken& cancel) const {
    cancel.check();
    auto input = FileSystemAdapter{}.openRead(options.archivePath);
    auto reader = archives.createReader(input, options.password, options.archivePath, &cancel);
    auto info = reader->info();
    auto scanned = reader->scan(progress, cancel);
    return {std::move(info), scanned};
}

} // namespace bm
