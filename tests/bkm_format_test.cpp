#include "core/archive/bkm_format.h"
#include "core/common/path_validator.h"
#include "core/codec/crypto/checksum.h"
#include <gtest/gtest.h>
#include <cstring>

namespace bm::bkm {

TEST(BkmFormat, HeaderLayoutAndValidation) {
    ArchiveHeader h;
    h.entryCount = 1;
    h.storedSize = h.plaintextSize = 0x100000021ULL;
    auto b = BkmFormat::writeHeader(h);
    ASSERT_EQ(b.size(), 212u);
    EXPECT_EQ(b.substr(0, 5), "BKMA\3");
    EXPECT_EQ(b[16], 1);
    EXPECT_EQ(b[24], 33);
    EXPECT_EQ(b[36], 1);
    auto size = h.storedSize + 212;
    EXPECT_EQ(BkmFormat::parseHeader(b, size).storedSize, h.storedSize);
    EXPECT_THROW(BkmFormat::parseHeader(b, size - 1), Error);
    EXPECT_THROW(BkmFormat::parseHeader(b, size + 1), Error);
    for (int i : {0, 4, 6, 8, 9, 10, 12, 40, 56, 72, 76, 116}) {
        auto invalid = b;
        invalid[i] = 7;
        auto crc = Crc32::compute(invalid.data(), 208);
        std::memcpy(invalid.data() + 208, &crc, 4);
        EXPECT_THROW(BkmFormat::parseHeader(invalid, size), Error) << i;
    }
    b[208] ^= 1;
    EXPECT_THROW(BkmFormat::parseHeader(b, size), Error);
    h.formatVersion = 1;
    h.flags = 2;
    h.storedSize = 48;
    h.kdfIterations = 200000;
    EXPECT_THROW(BkmFormat::validateHeader(h), Error);
    h.formatVersion = 3;
    EXPECT_THROW(BkmFormat::validateHeader(h), Error);
    h.cipherAlgo = 1;
    EXPECT_NO_THROW(BkmFormat::validateHeader(h));
    h.kdfIterations = 1;
    EXPECT_THROW(BkmFormat::validateHeader(h), Error);
}

TEST(BkmFormat, EntryBoundsAndMetadata) {
    ArchiveEntry e;
    e.path = "目录/设备";
    e.type = EntryType::DEVICE;
    e.extra = {1,2,3,4,5,6,7,8,9};
    e.metadata = Metadata{-8, 2, 3, 4, 128, "S-1-5", "S-1-6", {0,255,1}};
    auto b = BkmFormat::writeEntryHeader(e, 0);
    auto h = BkmFormat::parseEntryHeader(b.substr(0, 30));
    auto out = BkmFormat::parseEntry(b, h);
    EXPECT_EQ(out.extra, e.extra);
    ASSERT_TRUE(out.metadata);
    EXPECT_EQ(out.metadata->creationTime, -8);
    EXPECT_EQ(out.metadata->groupSid, "S-1-6");
    EXPECT_EQ(out.metadata->dacl, e.metadata->dacl);
    b.back() ^= 1;
    EXPECT_THROW(BkmFormat::parseEntry(b, h), Error);
    b[4] = 1;
    EXPECT_THROW(BkmFormat::parseEntryHeader(b.substr(0, 30)), Error);
    auto meta = BkmFormat::writeMetadata(*e.metadata);
    meta[44] = '\xff';
    EXPECT_THROW(BkmFormat::parseMetadata(meta), Error);
    e.extra.pop_back();
    EXPECT_THROW(BkmFormat::writeEntryHeader(e, 0), Error);
}

TEST(BkmFormat, WindowsPaths) {
    for (auto path : {"", "a//b", "../a", "a/.", "a/", "/a", "a\\b", "c:x", "abc.",
                      "x ", "a/NUL.txt", "com1", "LPT9.ext", "con .x", "\xff", "a\1"}) {
        EXPECT_THROW(PathValidator::validateRelativePath(path), Error) << path;
    }
    PathValidator paths;
    paths.insert("目录", true);
    paths.insert("目录/File", false);
    EXPECT_THROW(paths.insert("目录/file", false), Error);
    EXPECT_THROW(paths.insert("目录/File/x", false), Error);
    EXPECT_THROW(paths.insert("missing/x", false), Error);
    EXPECT_THROW(paths.insert(std::string(65536, 'a'), false), Error);
}

} // namespace bm
