#include "core/archive/archive.h"
#include "core/archive/bkm_records.h"
#include <gtest/gtest.h>
#include <type_traits>

static_assert(std::is_abstract_v<bm::CompressionCodec> && std::is_abstract_v<bm::Cipher>);
static_assert(int(bm::CompressionAlgo::NONE) == 0 && int(bm::CompressionAlgo::RLE) == 1 &&
              int(bm::CompressionAlgo::HUFFMAN) == 2 && int(bm::CompressionAlgo::LZ77) == 3);
static_assert(int(bm::CipherAlgo::NONE) == 0 && int(bm::CipherAlgo::AES_256_CBC) == 1);
static_assert(sizeof(bm::CipherParameters::iv) == 16 && sizeof(bm::CipherParameters::salt) == 16);

using namespace bm;

static_assert(std::is_abstract_v<ArchiveReader> && std::is_abstract_v<ArchiveWriter>);
static_assert(std::has_virtual_destructor_v<ArchiveReader>);
static_assert(std::has_virtual_destructor_v<ArchiveWriter>);
static_assert(sizeof(bkm::EntryHeader::dataLen) == 8);
static_assert(sizeof(bkm::ArchiveHeader::payloadHash) == 32);
static_assert(static_cast<int>(EntryType::SOCKET) == 7);

TEST(ArchiveTypes, DefaultsAndOwnedFields) {
    bkm::ArchiveHeader header;
    EXPECT_EQ(header.formatVersion, 3);
    EXPECT_EQ(header.flags, 0);
    EXPECT_EQ(header.cipherAlgo, 0);
    EXPECT_EQ(bkm::MetadataRecord{}.metaVersion, 1);
    ArchiveEntry entry;
    EXPECT_FALSE(entry.metadata);
    EXPECT_FALSE(entry.linkTarget);
    entry.metadata.emplace().dacl = {1, 0, 2};
    entry.dataLen = 1ull << 34;
    auto copy = entry;
    entry.metadata.reset();
    ASSERT_TRUE(copy.metadata);
    EXPECT_EQ(copy.metadata->dacl.size(), 3u);
    EXPECT_EQ(copy.dataLen, 1ull << 34);
}
