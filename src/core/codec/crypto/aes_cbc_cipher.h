#pragma once

#include "core/codec/codec.h"
#include <openssl/evp.h>

namespace bm {

class AesCbcCipher final : public Cipher {
public:
    AesCbcCipher(CipherMode mode, std::string_view password, CipherParameters& parameters);
    size_t update(const void* input, size_t size, void* output) override;
    size_t final(void* output) override;

private:
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> context;
    bool encrypt;
};

} // namespace bm
