#include "rle_codec.h"
#include "core/common/error.h"
#include <algorithm>

namespace bm {
namespace {
size_t detectRun(std::string_view input) {
    size_t n = 1;
    while (n < input.size() && n < 128 && input[n] == input.front()) ++n;
    return n;
}

size_t mergeLiterals(std::string_view input) {
    size_t n = 1;
    while (n < input.size() && n < 128 && detectRun(input.substr(n)) < 3) ++n;
    return n;
}
}

CompressionResult RleCodec::compressChunk(std::string_view input, std::string& output) const {
    auto original = input.size();
    output.clear();
    while (!input.empty()) {
        auto n = detectRun(input);
        if (n >= 3) {
            output += static_cast<char>(257 - n);
            output += input.front();
        } else {
            n = mergeLiterals(input);
            output += static_cast<char>(n - 1);
            output.append(input.data(), n);
        }
        input.remove_prefix(n);
    }
    return {output.size() < original, output.size()};
}

void RleCodec::decompressChunk(std::string_view input, uint32_t expected, std::string& output) const {
    output.clear();
    while (!input.empty()) {
        auto control = uint8_t(input.front());
        input.remove_prefix(1);
        bool literal = control < 128;
        size_t n = literal ? control + 1 : 257 - control;
        size_t consumed = literal ? n : 1;
        if (control == 128 || input.size() < consumed || n > expected - output.size()) {
            throw Error(ErrorCode::INTEGRITY, "RLE 控制字节或段长度无效");
        }
        if (literal) output.append(input.data(), n);
        else output.append(n, input.front());
        input.remove_prefix(consumed);
    }
    if (output.size() != expected) throw Error(ErrorCode::INTEGRITY, "RLE 解码长度不符");
}

} // namespace bm
