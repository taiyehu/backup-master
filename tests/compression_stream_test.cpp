#include "core/codec/stream/compression_stream.h"
#include <gtest/gtest.h>
#include <algorithm>

namespace bm {
namespace {
struct Buffer : IByteSink, IByteSource {
    std::string data;
    size_t pos{};
    void write(const void* bytes, size_t size) override {
        data.append(static_cast<const char*>(bytes), size);
    }
    size_t read(void* buffer, size_t capacity) override {
        auto n = std::min({capacity, size_t(3), data.size() - pos});
        std::memcpy(buffer, data.data() + pos, n);
        pos += n;
        return n;
    }
};

std::string decode(Buffer& stream, CompressionAlgo algo, uint32_t limit, uint64_t total) {
    stream.pos = 0;
    DecompressSource source(stream, algo, limit, total);
    char block[37];
    std::string result;
    while (auto n = source.read(block, sizeof(block))) result.append(block, n);
    return result;
}

TEST(CompressionStream, RawFallbackAndLastChunk) {
    for (auto algo : {CompressionAlgo::RLE, CompressionAlgo::HUFFMAN, CompressionAlgo::LZ77}) {
        Buffer stream;
        CompressSink sink(stream, algo, 4096);
        std::string input(8192, 'x');
        input += "abc";
        sink.write(input.data(), 1);
        sink.write(input.data() + 1, input.size() - 1);
        sink.finish();
        EXPECT_THROW(sink.finish(), Error);
        ASSERT_LT(stream.data.size(), input.size());
        ASSERT_EQ(stream.data[8], 1);
        EXPECT_EQ(stream.data.substr(stream.data.size() - 15), std::string("\3\0\0\0\3\0\0\0\0\0\0\0abc", 15));
        EXPECT_EQ(decode(stream, algo, 4096, input.size()), input);
        EXPECT_THROW(decode(stream, algo, 4096, input.size() - 3), Error);
        stream.data.pop_back();
        EXPECT_THROW(decode(stream, algo, 4096, input.size()), Error);
    }
}

TEST(CompressionStream, BadHeader) {
    Buffer stream;
    auto algo = CompressionAlgo::RLE;
    CompressSink sink(stream, algo, 4);
    sink.write("abcd", 4);
    sink.finish();
    for (int i : {0, 4, 8, 9, 11}) {
        stream.data[i] ^= 4;
        EXPECT_THROW(decode(stream, algo, 4, 4), Error);
        stream.data[i] ^= 4;
    }
    EXPECT_THROW(CodecFactory::createCompressionCodec(CompressionAlgo::NONE), Error);
}
} // namespace
} // namespace bm
