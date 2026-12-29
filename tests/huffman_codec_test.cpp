#include "core/codec/compress/huffman_codec.h"
#include "core/common/error.h"
#include <gtest/gtest.h>

namespace bm {

TEST(HuffmanCodec, BinaryAndBoundaryRoundTrip) {
    HuffmanCodec codec;
    EXPECT_EQ(codec.algo(), CompressionAlgo::HUFFMAN);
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

TEST(HuffmanCodec, CanonicalTiesAndFrequencyValidation) {
    HuffmanCodec codec;
    std::string bytes, output;
    codec.compressChunk("abc", bytes);
    ASSERT_EQ(bytes.size(), 1033u);
    // a=10 b=11 c=0，最后三位填零。
    EXPECT_EQ(uint8_t(bytes[1032]), 0xb0);
    EXPECT_EQ(bytes[1024], 5);
    bytes.back() |= 7;
    codec.decompressChunk(bytes, 3, output);
    EXPECT_EQ(output, "abc");
    bytes[1024] = 6;
    EXPECT_THROW(codec.decompressChunk(bytes, 3, output), Error);
    codec.compressChunk("aaaa", bytes);
    EXPECT_EQ(bytes.back(), 0);
    bytes.back() = '\x80';
    EXPECT_THROW(codec.decompressChunk(bytes, 4, output), Error);
    bytes[0] = 1;
    EXPECT_THROW(codec.decompressChunk(bytes, 4, output), Error);
}

} // namespace bm
