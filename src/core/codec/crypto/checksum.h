#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <openssl/evp.h>

namespace bm {

struct Crc32 {
    // seed 为上一段的返回值，首次内部寄存器的初值为 0xFFFFFFFF。
    static uint32_t compute(const void* data, size_t size, uint32_t seed = 0);
};

class Sha256Hasher {
public:
    using Digest = std::array<uint8_t, 32>;

    Sha256Hasher();
    void update(const void* data, size_t size);
    Digest final();
    static bool equals(const Digest& a, const Digest& b) noexcept;

private:
    void reset();
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context;
};

} // namespace bm
