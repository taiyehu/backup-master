#pragma once

#include "core/codec/codec.h"

namespace bm {

class HuffmanCodec final : public CompressionCodec {
public:
    CompressionAlgo algo() const noexcept override { return CompressionAlgo::HUFFMAN; }
    CompressionResult compressChunk(std::string_view input, std::string& output) const override;
    void decompressChunk(std::string_view input, uint32_t expectedSize, std::string& output) const override;
};

} // namespace bm
