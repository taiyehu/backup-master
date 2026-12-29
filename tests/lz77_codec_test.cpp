#include "core/codec/compress/lz77_codec.h"
#include "core/common/error.h"
#include <gtest/gtest.h>

namespace bm {

TEST(Lz77Codec, BinaryAndBoundaryRoundTrip) {
    Lz77Codec codec;
    EXPECT_EQ(codec.algo(), CompressionAlgo::LZ77);
    std::string binary;
    for (int i = 0; i < 1024; ++i) binary += static_cast<char>(i % 256);
    for (auto input : {std::string{}, std::string(1, 'x'), binary, std::string(70000, 'a'),
                       binary + std::string(129, 'b') + binary}) {
        std::string stored, output;
        auto result = codec.compressChunk(input, stored);
        EXPECT_EQ(result.bytes, stored.size());
        EXPECT_EQ(result.compressed, stored.size() < input.size());
        codec.decompressChunk(stored, uint32_t(input.size()), output);
        EXPECT_EQ(output, input);
        EXPECT_THROW(codec.decompressChunk(stored, uint32_t(input.size() + 1), output), Error);
        if (!stored.empty()) {
            stored.pop_back();
            EXPECT_THROW(codec.decompressChunk(stored, uint32_t(input.size()), output), Error);
        }
    }
}

TEST(Lz77Codec, LimitOverlapAndNearestTie) {
    Lz77Codec codec;
    std::string bytes, output;
    codec.compressChunk(std::string(259, 'a'), bytes);
    EXPECT_EQ(bytes, std::string("\x02" "a\x01\0\xff", 5));
    codec.compressChunk("abcXabcYabc", bytes);
    EXPECT_EQ(bytes.substr(bytes.size() - 3), std::string("\x04\0\0", 3));
    auto input = "abc" + std::string(32765, 'x') + "abc";
    codec.compressChunk(input, bytes);
    EXPECT_EQ(bytes.substr(bytes.size() - 3), std::string("\0\x80\0", 3));
    codec.decompressChunk(bytes, 32771, output);
    EXPECT_EQ(output, input);
    bytes[bytes.size() - 3] = 1;
    EXPECT_THROW(codec.decompressChunk(bytes, 32771, output), Error);
    EXPECT_THROW(codec.decompressChunk(std::string(4, '\1'), 4, output), Error);
    EXPECT_THROW(codec.decompressChunk(std::string("\x02" "a\0\0\0", 5), 4, output), Error);
    EXPECT_THROW(codec.decompressChunk(std::string("\0ab", 3), 1, output), Error);
}

} // namespace bm
