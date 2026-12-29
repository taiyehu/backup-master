#include "core/codec/crypto/checksum.h"
#include "core/common/error.h"
#include <gtest/gtest.h>

using namespace bm;

TEST(Crc32, IeeeCheckAndContinuation) {
    EXPECT_EQ(Crc32::compute(nullptr, 0), 0u);
    EXPECT_EQ(Crc32::compute("123456789", 9), 0xcbf43926u);
    auto seed = Crc32::compute("1234", 4);
    EXPECT_EQ(Crc32::compute(nullptr, 0, seed), seed);
    EXPECT_EQ(Crc32::compute("56789", 5, seed), 0xcbf43926u);
    EXPECT_THROW(Crc32::compute(nullptr, 1), Error);
}

TEST(Sha256, KnownDigestsAndReset) {
    const Sha256Hasher::Digest empty{
        0xe3,0xb0,0xc4,0x42,0x98,0xfc,0x1c,0x14,0x9a,0xfb,0xf4,0xc8,0x99,0x6f,0xb9,0x24,
        0x27,0xae,0x41,0xe4,0x64,0x9b,0x93,0x4c,0xa4,0x95,0x99,0x1b,0x78,0x52,0xb8,0x55};
    const Sha256Hasher::Digest abc{
        0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
        0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};
    Sha256Hasher hash;
    hash.update(nullptr, 0);
    EXPECT_EQ(hash.final(), empty);
    hash.update("abc", 3);
    EXPECT_EQ(hash.final(), abc);
    hash.update("a", 1);
    hash.update("bc", 2);
    auto actual = hash.final();
    EXPECT_TRUE(Sha256Hasher::equals(actual, abc));
    actual.back() ^= 1;
    EXPECT_FALSE(Sha256Hasher::equals(actual, abc));
    EXPECT_THROW(hash.update(nullptr, 1), Error);
}
