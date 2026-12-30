#pragma once

#include "error.h"
#include <openssl/rand.h>
#include <iomanip>
#include <sstream>

namespace bm {

inline std::string newUuid() {
    unsigned char bytes[16]{};
    if (RAND_bytes(bytes, 16) != 1) throw Error(ErrorCode::INTERNAL, "无法生成唯一标识");
    bytes[6] = (bytes[6] & 15) | 64;
    bytes[8] = (bytes[8] & 63) | 128;
    std::ostringstream text;
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) text << '-';
        text << std::hex << std::setw(2) << std::setfill('0') << int(bytes[i]);
    }
    return text.str();
}

} // namespace bm
