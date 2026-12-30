#include "core/codec/crypto/aes_cbc_cipher.h"
#include "core/common/error.h"
#include <gtest/gtest.h>

namespace bm {

TEST(AesCbc, IndependentVector) {
    // Python hashlib.pbkdf2_hmac 和 cryptography AES-CBC，16 字节明文加完整填充块。
    CipherParameters parameters;
    for (uint8_t i = 0; i < 16; ++i) {
        parameters.iv[i] = uint8_t(i + 16);
        parameters.salt[i] = i;
    }
    const unsigned char bytes[]{
        0xb0,0x63,0x59,0xfd,0x6b,0x68,0x38,0x65,0xf0,0xd9,0x90,0x78,0x1b,0x1c,0xba,0x59,
        0x4d,0x48,0x23,0xac,0x10,0x2d,0xc4,0x76,0x8c,0x60,0x70,0x74,0x6e,0x1e,0xfb,0xcd};
    char plain[64]{};
    AesCbcCipher cipher(CipherMode::DECRYPT, "test", parameters);
    size_t n = cipher.update(bytes, 7, plain);
    n += cipher.update(bytes + 7, 25, plain + n);
    n += cipher.final(plain + n);
    EXPECT_EQ(std::string(plain, n), "0123456789abcdef");
    EXPECT_THROW(cipher.final(plain), Error);
    AesCbcCipher truncated(CipherMode::DECRYPT, "test", parameters);
    truncated.update(bytes, 31, plain);
    try {
        truncated.final(plain);
        FAIL();
    } catch (const Error& e) {
        EXPECT_EQ(e.code(), ErrorCode::INTEGRITY);
    }
}

TEST(AesCbc, FreshParametersAndFullPadding) {
    CipherParameters a, b;
    AesCbcCipher first(CipherMode::ENCRYPT, "口令", a), second(CipherMode::ENCRYPT, "口令", b);
    EXPECT_NE(a.iv, b.iv);
    EXPECT_NE(a.salt, b.salt);
    char buffer[64]{};
    EXPECT_EQ(first.final(buffer), 16u);
    EXPECT_EQ(second.update("0123456789abcdef", 16, buffer), 16u);
    EXPECT_EQ(second.final(buffer + 16), 16u);
    EXPECT_THROW(AesCbcCipher(CipherMode::ENCRYPT, "", a), Error);
}

} // namespace bm
