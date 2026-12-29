#include "checksum.h"
#include "core/common/error.h"
#include <openssl/crypto.h>

namespace bm {
namespace {

constexpr auto buildTable() {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t value = i;
        for (int bit = 0; bit < 8; ++bit) {
            value = (value >> 1) ^ ((value & 1) ? 0xedb88320u : 0u);
        }
        table[i] = value;
    }
    return table;
}

void checkInput(const void* data, size_t size) {
    if (!data && size) {
        throw Error(ErrorCode::INVALID_ARG, "校验数据为空指针");
    }
}

} // namespace

uint32_t Crc32::compute(const void* data, size_t size, uint32_t seed) {
    checkInput(data, size);
    static constexpr auto table = buildTable();
    auto bytes = static_cast<const uint8_t*>(data);
    uint32_t crc = ~seed;
    for (size_t i = 0; i < size; ++i) {
        crc = (crc >> 8) ^ table[(crc ^ bytes[i]) & 0xff];
    }
    return ~crc;
}

Sha256Hasher::Sha256Hasher() : context(EVP_MD_CTX_new(), EVP_MD_CTX_free) {
    reset();
}

void Sha256Hasher::reset() {
    if (!context || EVP_DigestInit_ex2(context.get(), EVP_sha256(), nullptr) != 1) {
        throw Error(ErrorCode::INTERNAL, "无法初始化 SHA-256");
    }
}

void Sha256Hasher::update(const void* data, size_t size) {
    checkInput(data, size);
    if (size && EVP_DigestUpdate(context.get(), data, size) != 1) {
        throw Error(ErrorCode::INTERNAL, "无法更新 SHA-256");
    }
}

Sha256Hasher::Digest Sha256Hasher::final() {
    Digest digest{};
    unsigned int length{};
    if (EVP_DigestFinal_ex(context.get(), digest.data(), &length) != 1 ||
        length != digest.size()) {
        throw Error(ErrorCode::INTERNAL, "无法完成 SHA-256 计算");
    }
    reset();
    return digest;
}

bool Sha256Hasher::equals(const Digest& a, const Digest& b) noexcept {
    return CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

} // namespace bm
