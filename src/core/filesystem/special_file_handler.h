#pragma once

#include "file_system_adapter.h"
#include "core/archive/archive.h"

namespace bm {

class SpecialFileHandler {
public:
    static bool isSupported(EntryType type) noexcept;
    static void restore(const ArchiveEntry& entry, const std::string& root,
                        const std::function<void(const std::string&)>& onCreated);
};

} // namespace bm
