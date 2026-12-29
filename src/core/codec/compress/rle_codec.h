#pragma once

#include "core/codec/codec.h"

namespace bm {

class RleCodec final : public CompressionCodec {
public:
    CompressionAlgo algo() const noexcept override { return CompressionAlgo::RLE; }
    CompressionResult compressChunk(std::string_view input, std::string& output) const override;
    void decompressChunk(std::string_view input, uint32_t expectedSize, std::string& output) const override;
};

} // namespace bm
