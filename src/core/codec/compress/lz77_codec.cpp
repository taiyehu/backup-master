#include "lz77_codec.h"
#include "core/common/error.h"
#include <algorithm>

#include <vector>

namespace bm {
namespace {
constexpr size_t window = 32768;
constexpr size_t maxLength = 258;

class Window {
public:
    explicit Window(std::string_view input) : bytes(input), heads(65536, 0), previous(window) {}

    void updateHashChain(size_t i) {
        if (bytes.size() - i < 3) return;
        auto& head = heads[hash(i)];
        previous[i % window] = head;
        head = i + 1;
    }

    std::pair<size_t, size_t> findLongestMatch(size_t i) const {
        size_t limit = std::min(maxLength, bytes.size() - i);
        if (limit < 3) return {};
        size_t best = 0, distance = 0;
        // 链从近到远，等长时保留先找到的匹配。0 为空，位置以 i+1 保存。
        for (size_t pos = heads[hash(i)]; pos && i - (pos - 1) <= window;
             pos = previous[(pos - 1) % window]) {
            size_t candidate = pos - 1;
            size_t n = 0;
            while (n < limit && bytes[candidate + n] == bytes[i + n]) ++n;
            if (n >= 3 && n > best) {
                best = n;
                distance = i - candidate;
                if (best == limit) break;
            }
        }
        return {distance, best};
    }

private:
    size_t hash(size_t i) const {
        return ((uint8_t(bytes[i]) * 257u + uint8_t(bytes[i + 1])) * 257u + uint8_t(bytes[i + 2])) & 65535;
    }
    std::string_view bytes;
    std::vector<size_t> heads, previous;
};

void require(bool valid) {
    if (!valid) throw Error(ErrorCode::INTEGRITY, "LZ77 距离、长度或编码无效");
}
} // namespace

CompressionResult Lz77Codec::compressChunk(std::string_view input, std::string& output) const {
    output.clear();
    Window index(input);
    size_t i = 0;
    while (i < input.size()) {
        size_t control = output.size();
        output.push_back(0);
        for (unsigned bit = 0; bit < 8 && i < input.size(); ++bit) {
            auto [distance, length] = index.findLongestMatch(i);
            if (!length) {
                output += input[i];
                length = 1;
            } else {
                output[control] |= static_cast<char>(1u << bit);
                output += static_cast<char>(distance & 255);
                output += static_cast<char>(distance >> 8);
                output += static_cast<char>(length - 3);
            }
            for (size_t j = 0; j < length; ++j) index.updateHashChain(i++);
        }
    }
    return {output.size() < input.size(), output.size()};
}

void Lz77Codec::decompressChunk(std::string_view input, uint32_t expected, std::string& output) const {
    output.clear();
    auto take = [&]() {
        require(!input.empty());
        auto c = uint8_t(input.front());
        input.remove_prefix(1);
        return c;
    };
    while (output.size() < expected) {
        auto control = take();
        for (unsigned bit = 0; bit < 8 && output.size() < expected; ++bit) {
            if (!(control & (1u << bit))) {
                output += static_cast<char>(take());
                continue;
            }
            size_t distance = take();
            distance += size_t(take()) << 8;
            size_t length = size_t(take()) + 3;
            require(distance && distance <= window && distance <= output.size() &&
                    length <= expected - output.size());
            // 允许匹配段与正在写入的输出重叠。
            while (length--) output.push_back(output[output.size() - distance]);
        }
    }
    require(input.empty());
}

} // namespace bm
