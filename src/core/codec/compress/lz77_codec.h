#pragma once

#include "core/codec/codec.h"

namespace bm {

class Lz77Codec final : public CompressionCodec {
public:
    CompressionAlgo algo() const noexcept override { return CompressionAlgo::LZ77; }
    CompressionResult compressChunk(std::string_view input, std::string& output) const override;
    void decompressChunk(std::string_view input, uint32_t expectedSize, std::string& output) const override;
};

} // namespace bm
