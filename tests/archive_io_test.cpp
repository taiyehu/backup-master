#include "file_fixture.h"
#include "core/operations/restore/restore_service.h"
#include "core/archive/archive_factory.h"
#include "core/archive/stream/file_stream.h"
#include "core/codec/crypto/checksum.h"
#include "core/task/progress.h"

namespace bm::test {
namespace {

// 用 Python struct 小端打包，zlib.crc32 和 hashlib.sha256 独立生成，文件 x 内容 abc。
std::string sample() {
    std::string hex =
        "424b4d4103000000000000000000000001000000000000002200000000000000"
        "2200000000000000000000000000000000000000000000000000000000000000"
        "000000000000000000000000000000008551d0dbddcc8144308fbeead8ff8987"
        "7f5e70b10786fff3fe324119504b380600000000000000000000000000000000"
        "0000000000000000000000000000000000000000000000000000000000000000"
        "0000000000000000000000000000000000000000000000000000000000000000"
        "00000000000000000000000000000000c4b5e3d7010001000000030000000000"
        "00000000000000000000c2412435780ab5d978616263";
    std::string bytes;
    for (size_t i = 0; i < hex.size(); i += 2) {
        bytes += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    }
    return bytes;
}

void seal(std::string& bytes) {
    auto crc = Crc32::compute(bytes.data(), 208);
    std::memcpy(bytes.data() + 208, &crc, 4);
}

class ChangingSource : public IByteSource {
public:
    bool second{}, done{};
    size_t read(void* data, size_t) override {
        if (done) return 0;
        done = true;
        *static_cast<char*>(data) = second ? 'b' : 'a';
        return 1;
    }
    void rewind() override {
        second = true;
        done = false;
    }
};

class ArchiveIO : public FileFixture {
protected:
    ArchiveFactory factory;
    ProgressReporter progress;
    CancelToken cancel;
};

TEST_F(ArchiveIO, V3StreamingAndRewind) {
    auto path = root + "/out";
    put(root + "/in", std::string(140000, 'x'));
    auto input = fs.openRead(root + "/in");
    FileByteSource source(input, "in");
    auto writer = factory.createWriter(fs.createWrite(path));
    ArchiveEntry e;
    e.path = "d";
    e.type = EntryType::DIRECTORY;
    writer->writeEntry(e, nullptr, cancel);
    e.type = EntryType::REGULAR;
    e.path = "d/a";
    e.dataLen = 140000;
    writer->writeEntry(e, &source, cancel);
    e.type = EntryType::HARDLINK;
    e.path = "d/b";
    e.linkTarget = "d/a";
    e.dataLen = 3;
    writer->writeEntry(e, nullptr, cancel);
    writer->finish(cancel);
    EXPECT_THROW(writer->finish(cancel), Error);
    auto file = fs.openRead(path);
    auto reader = factory.createReader(file);
    EXPECT_EQ(reader->info().version, 3);
    ASSERT_EQ(reader->nextEntry()->path, "d");
    ASSERT_EQ(reader->nextEntry()->path, "d/a");
    char c{};
    ASSERT_EQ(reader->readEntryData(&c, 1), 1u);
    EXPECT_EQ(c, 'x');
    EXPECT_EQ(reader->nextEntry()->linkTarget, "d/a");
    EXPECT_FALSE(reader->nextEntry());
    reader->finish();
    reader = factory.createReader(file);
    uint64_t calls = 0;
    auto result = reader->scan(progress, cancel, [&](const auto&, auto i) { EXPECT_EQ(i, calls++); });
    EXPECT_EQ(calls, 3u);
    EXPECT_EQ(result.plaintextSize, 140100u);
}

TEST_F(ArchiveIO, RejectChangedSourceAndCancellation) {
    ChangingSource source;
    ArchiveEntry e;
    e.path = "a";
    e.dataLen = 1;
    auto writer = factory.createWriter(fs.createWrite(root + "/out"));
    EXPECT_THROW(writer->writeEntry(e, &source, cancel), Error);
    EXPECT_THROW(writer->finish(cancel), Error);
    writer->abort();
    writer->abort();
    fs.remove(root + "/out");
    writer = factory.createWriter(fs.createWrite(root + "/out"));
    cancel.request();
    EXPECT_THROW(writer->finish(cancel), Error);
    fs.remove(root + "/out");
}

TEST_F(ArchiveIO, RestoreIndependentV3IntoOccupiedLocation) {
    put(root + "/renamed.bkm", sample());
    RestoreService(factory).restore({root + "/renamed.bkm", root}, progress, cancel);
    EXPECT_EQ(get(root + "/x"), "abc");
    EXPECT_EQ(get(root + "/renamed.bkm"), sample());
}

TEST_F(ArchiveIO, IndependentV3AndScanCancellation) {
    auto path = root + "/in";
    put(path, sample());
    auto file = fs.openRead(path);
    auto reader = factory.createReader(file);
    EXPECT_EQ(reader->info().version, 3);
    EXPECT_EQ(reader->nextEntry()->path, "x");
    char data[4]{};
    EXPECT_EQ(reader->readEntryData(data, 4), 3u);
    EXPECT_STREQ(data, "abc");
    reader->finish();
    reader = factory.createReader(file);
    EXPECT_THROW(reader->scan(progress, cancel, [&](const auto&, auto) { cancel.request(); }), Error);
    EXPECT_THROW(reader->nextEntry(), Error);
    reader = factory.createReader(file);
    EXPECT_THROW(reader->finish(), Error);
}

TEST_F(ArchiveIO, DamageAndCallbackOrdering) {
    auto path = root + "/in";
    auto verify = [&](std::string bytes, ErrorCode expected, int calls = 0) {
        put(path, bytes);
        int seen = 0;
        try {
            auto file = fs.openRead(path);
            factory.createReader(file)->scan(progress, cancel, [&](const auto&, auto) { ++seen; });
            FAIL() << "accepted corrupt archive";
        } catch (const Error& error) {
            EXPECT_EQ(error.code(), expected);
        }
        EXPECT_EQ(seen, calls);
    };
    verify(sample().substr(0, 127), ErrorCode::FORMAT);
    verify(sample().substr(0, 245), ErrorCode::FORMAT);
    verify(sample() + "!", ErrorCode::FORMAT);
    for (int offset : {9, 16, 80, 242, 245}) {
        auto b = sample();
        b[offset] ^= 1;
        seal(b);
        verify(b, offset == 80 || offset == 245 ? ErrorCode::INTEGRITY : ErrorCode::FORMAT,
               offset == 80 ? 1 : 0);
    }
}

TEST_F(ArchiveIO, RejectMultipleObjectsOnRead) {
    auto bytes = sample();
    auto entry = bytes.substr(212);
    entry[30] = 'y';
    auto crc = Crc32::compute(entry.data() + 30, 1, Crc32::compute(entry.data(), 26));
    std::memcpy(entry.data() + 26, &crc, 4);
    bytes += entry;
    bytes[16] = 2;
    bytes[24] = bytes[32] = 68;
    Sha256Hasher hash;
    hash.update(bytes.data() + 212, 68);
    auto digest = hash.final();
    std::memcpy(bytes.data() + 80, digest.data(), digest.size());
    seal(bytes);
    auto path = root + "/multiple.bkm";
    put(path, bytes);
    auto file = fs.openRead(path);
    auto reader = factory.createReader(file);
    ASSERT_EQ(reader->nextEntry()->path, "x");
    EXPECT_THROW(reader->nextEntry(), Error);
    EXPECT_THROW(RestoreService(factory).restore({path, root + "/dest"}, progress, cancel), Error);
    EXPECT_FALSE(fs.exists(root + "/dest"));
}

TEST_F(ArchiveIO, TransformMatrixAndTamper) {
    std::string data = std::string(70000, 'z') + "不可泄露的内容";
    auto path = root + "/archive";
    put(root + "/file", data);
    auto original = fs.openRead(root + "/file");
    FileByteSource source(original, "file");
    for (auto algo : {CompressionAlgo::NONE, CompressionAlgo::RLE, CompressionAlgo::HUFFMAN, CompressionAlgo::LZ77}) {
        for (auto cipher : {CipherAlgo::NONE, CipherAlgo::AES_256_CBC}) {
            ArchiveOptions options{algo, cipher, "测试口令", 4096};
            auto writer = factory.createWriter(fs.createWrite(path), options);
            ArchiveEntry entry;
            entry.path = "文件名.txt";
            entry.dataLen = data.size();
            source.rewind();
            writer->writeEntry(entry, &source, cancel);
            writer->finish(cancel);
            auto bytes = get(path);
            auto file = fs.openRead(path);
            auto reader = factory.createReader(file, options.password);
            ASSERT_EQ(reader->info().cipher, cipher);
            ASSERT_EQ(reader->info().compression, algo);
            ASSERT_EQ(reader->nextEntry()->path, entry.path);
            std::string decoded(data.size(), 0);
            EXPECT_EQ(reader->readEntryData(decoded.data(), decoded.size()), data.size());
            reader->finish();
            EXPECT_EQ(decoded, data);
            auto dest = root + "/roundtrip";
            auto restored = RestoreService(factory).restore({path, dest, MetadataMode::NONE, options.password},
                                                            progress, cancel);
            EXPECT_EQ(get(restored.actualPath), data);
            fs.remove(restored.actualPath);
            if (cipher != CipherAlgo::NONE) {
                EXPECT_EQ(bytes.find(entry.path), bytes.npos);
                EXPECT_EQ(bytes.find("不可泄露的内容"), bytes.npos);
                EXPECT_EQ(bytes.find(options.password), bytes.npos);
                EXPECT_EQ((bytes.size() - 212) % 16, 0u);
                try {
                    factory.createReader(file, "错误")->scan(progress, cancel);
                    FAIL();
                } catch (const Error& e) {
                    EXPECT_EQ(e.code(), ErrorCode::PASSWORD);
                }
                file.reset();
                bytes[bytes.size() - 17] ^= 1;
                put(path, bytes);
                file = fs.openRead(path);
                EXPECT_THROW(factory.createReader(file, options.password)->scan(progress, cancel), Error);
            }
            file.reset();
            fs.remove(path);
        }
    }
}

} // namespace
} // namespace bm::test
