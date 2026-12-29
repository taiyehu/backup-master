#pragma once

#include "core/archive/archive_factory.h"
#include "core/task/progress.h"

namespace bm {

struct VerifyOptions {
    std::string archivePath;
    std::string_view password{};
};

struct VerifyReport {
    ArchiveInfo info;
    ScanResult scanned;
};

class VerifyService {
public:
    explicit VerifyService(const ArchiveFactory& factory) : archives(factory) {}
    VerifyReport verify(const VerifyOptions& options, ProgressReporter& progress, const CancelToken& cancel) const;
private:
    const ArchiveFactory& archives;
};

} // namespace bm
