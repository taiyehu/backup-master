#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace bm {

enum class CompressionAlgo : uint8_t { NONE, RLE, HUFFMAN, LZ77 };
enum class CipherAlgo : uint8_t { NONE, AES_256_CBC };
enum class CipherMode { ENCRYPT, DECRYPT };

struct CipherParameters {
    std::array<uint8_t, 16> iv{}, salt{};
    uint32_t kdfIterations = 200000;
};

struct CompressionResult {
    bool compressed;
    size_t bytes;
};

class CompressionCodec {
public:
    virtual ~CompressionCodec() = default;
    virtual CompressionAlgo algo() const noexcept = 0;
    // 输入输出不重叠。output 保留编码体，调用者在无收益时改写原始块。
    virtual CompressionResult compressChunk(std::string_view input, std::string& output) const = 0;
    virtual void decompressChunk(std::string_view input, uint32_t expectedSize,
                                 std::string& output) const = 0;
};

class Cipher {
public:
    virtual ~Cipher() = default;
    // 调用方提供 size + 16 字节空间，final 需要 16 字节。
    virtual size_t update(const void* input, size_t size, void* output) = 0;
    virtual size_t final(void* output) = 0;
};

class CodecFactory {
public:
    static std::unique_ptr<CompressionCodec> createCompressionCodec(CompressionAlgo algorithm);
    static std::unique_ptr<Cipher> createCipher(CipherAlgo algorithm, CipherMode mode,
                                                std::string_view password, CipherParameters& parameters);
};

} // namespace bm
