#pragma once

#include "core/codec/codec.h"
#include "core/common/byte_stream.h"

namespace bm {

class CompressSink final : public IByteSink {
public:
    CompressSink(IByteSink& next, CompressionAlgo algorithm, uint32_t chunkSize);
    void write(const void* data, size_t size) override;
    void finish();

private:
    void emitChunk();
    IByteSink& next;
    std::unique_ptr<CompressionCodec> codec;
    uint32_t limit;
    std::string raw;
    bool ended{};
};

class DecompressSource final : public IByteSource {
public:
    DecompressSource(IByteSource& source, CompressionAlgo algorithm, uint32_t chunkSize,
                     uint64_t plaintextSize);
    size_t read(void* buffer, size_t capacity) override;

private:
    void loadChunk();
    IByteSource& source;
    std::unique_ptr<CompressionCodec> codec;
    uint32_t limit;
    uint64_t left;
    std::string raw;
    size_t offset{};
};

} // namespace bm
