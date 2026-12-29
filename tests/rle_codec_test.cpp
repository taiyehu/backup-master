#include "core/codec/compress/rle_codec.h"
#include "core/common/error.h"
#include <gtest/gtest.h>

namespace bm {

TEST(RleCodec, BinaryAndBoundaryRoundTrip) {
    RleCodec codec;
    EXPECT_EQ(codec.algo(), CompressionAlgo::RLE);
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

TEST(RleCodec, PackBitsAndMalformedSegments) {
    RleCodec codec;
    std::string output;
    codec.compressChunk("aabbb", output);
    EXPECT_EQ(output, "\x01" "aa" "\xfe" "b");
    codec.compressChunk(std::string(128, 'x'), output);
    EXPECT_EQ(output, "\x81x");
    codec.decompressChunk("\xffx", 2, output);
    EXPECT_EQ(output, "xx");
    for (auto bad : {"\x80x", "\x02x", "\xff", "\x81x"}) {
        try {
            codec.decompressChunk(bad, 2, output);
            FAIL();
        } catch (const Error& e) {
            EXPECT_EQ(e.code(), ErrorCode::INTEGRITY);
        }
    }
}

} // namespace bm
