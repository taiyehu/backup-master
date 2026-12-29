#pragma once

#include <cstdint>

namespace bm {

enum class EntryType : std::uint8_t {
    REGULAR = 1, DIRECTORY, SYMLINK, HARDLINK, PIPE, DEVICE, SOCKET
};

} // namespace bm
