#include "cipher_stream.h"
#include "core/codec/crypto/aes_cbc_cipher.h"
#include <cstring>
#include <algorithm>

namespace bm {

std::unique_ptr<Cipher> CodecFactory::createCipher(CipherAlgo algorithm, CipherMode mode,
        std::string_view password, CipherParameters& parameters) {
    if (algorithm != CipherAlgo::AES_256_CBC) throw Error(ErrorCode::UNSUPPORTED, "不支持的加密算法");
    return std::make_unique<AesCbcCipher>(mode, password, parameters);
}

void EncryptSink::write(const void* data, size_t size) {
    auto bytes = static_cast<const unsigned char*>(data);
    if (!data && size) throw Error(ErrorCode::INVALID_ARG, "加密输入为空");
    while (size) {
        size_t n = std::min<size_t>(size, buffer.size() - 16);
        auto produced = cipher->update(bytes, n, buffer.data());
        if (produced) next.write(buffer.data(), produced);
        bytes += n;
        size -= n;
    }
}

void EncryptSink::finish() {
    auto n = cipher->final(buffer.data());
    next.write(buffer.data(), n);
}

DecryptSource::~DecryptSource() {
    OPENSSL_cleanse(plain.data(), plain.size());
}

size_t DecryptSource::read(void* buffer, size_t capacity) {
    if (!capacity) return 0;
    if (!buffer) throw Error(ErrorCode::INVALID_ARG, "解密缓冲区为空");
    while (begin == end) {
        if (ended) return 0;
        begin = 0;
        auto n = source.read(stored.data(), stored.size());
        if (n) {
            end = cipher->update(stored.data(), n, plain.data());
        } else {
            ended = true;
            end = cipher->final(plain.data());
        }
    }
    auto n = std::min(capacity, end - begin);
    std::memcpy(buffer, plain.data() + begin, n);
    begin += n;
    return n;
}

} // namespace bm
