#include "core/archive/stream/file_stream.h"
#include "file_fixture.h"
#include <array>

namespace bm::test {

TEST_F(FileFixture, StreamRoundTripAndRewind) {
    for (size_t length : {0u, 256u, 2u * 1024 * 1024 + 13}) {
        const auto path = root + "/data";
        std::vector<uint8_t> input(length);
        for (size_t i = 0; i < length; ++i) {
            input[i] = static_cast<uint8_t>(i);
        }
        {
            auto out = fs.createWrite(path);
            FileByteSink file(out, path);
            IByteSink& sink = file;
            sink.write(input.data(), input.size());
            file.flush();
        }
        {
            auto in = fs.openRead(path);
            FileByteSource file(in, path);
            IByteSource& source = file;
            std::vector<uint8_t> actual;
            std::array<uint8_t, 8191> buffer{};
            while (auto n = source.read(buffer.data(), buffer.size())) {
                actual.insert(actual.end(), buffer.data(), buffer.data() + n);
            }
            EXPECT_EQ(actual, input);
            EXPECT_EQ(source.read(buffer.data(), 1), 0u);
            source.rewind();
            EXPECT_EQ(source.read(buffer.data(), 1), length ? 1u : 0u);
        }
        fs.remove(path);
    }
}

TEST_F(FileFixture, ReadFailureIsNotEofAndReleasesHandle) {
    const auto path = root + "/write-only";
    try {
        auto writeOnly = fs.createWrite(path);
        FileByteSource source(writeOnly, path);
        char byte{};
        source.read(&byte, 1);
        FAIL();
    } catch (const Error& error) {
        EXPECT_EQ(error.code(), ErrorCode::IO);
        EXPECT_EQ(error.object(), path);
    }
    EXPECT_NO_THROW(fs.remove(path));
}

} // namespace bm::test
