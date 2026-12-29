#include "compression_stream.h"
#include "core/codec/compress/huffman_codec.h"
#include "core/codec/compress/lz77_codec.h"
#include "core/codec/compress/rle_codec.h"
#include <algorithm>
#include <cstring>

namespace bm {

std::unique_ptr<CompressionCodec> CodecFactory::createCompressionCodec(CompressionAlgo algorithm) {
    switch (algorithm) {
    case CompressionAlgo::RLE: return std::make_unique<RleCodec>();
    case CompressionAlgo::HUFFMAN: return std::make_unique<HuffmanCodec>();
    case CompressionAlgo::LZ77: return std::make_unique<Lz77Codec>();
    default: throw Error(ErrorCode::UNSUPPORTED, "不支持的压缩算法");
    }
}

CompressSink::CompressSink(IByteSink& target, CompressionAlgo algorithm, uint32_t chunkSize)
    : next(target), codec(CodecFactory::createCompressionCodec(algorithm)), limit(chunkSize) {
    if (!limit) throw Error(ErrorCode::INVALID_ARG, "分块大小不能为零");
}

void CompressSink::emitChunk() {
    if (raw.empty()) return;
    std::string encoded;
    bool use = codec->compressChunk(raw, encoded).compressed;
    auto& body = use ? encoded : raw;
    // 第三个小端字段的低字节为模式，另外三个字节保留为零。
    uint32_t header[]{uint32_t(raw.size()), uint32_t(body.size()), uint32_t(use)};
    next.write(header, sizeof(header));
    next.write(body.data(), body.size());
    raw.clear();
}

void CompressSink::write(const void* data, size_t size) {
    if (ended || (size && !data)) throw Error(ErrorCode::INVALID_ARG, "压缩流状态无效");
    auto bytes = static_cast<const char*>(data);
    while (size) {
        auto n = std::min(size, limit - raw.size());
        raw.append(bytes, n);
        bytes += n;
        size -= n;
        if (raw.size() == limit) emitChunk();
    }
}

void CompressSink::finish() {
    if (ended) throw Error(ErrorCode::INVALID_ARG, "压缩流已结束");
    ended = true;
    emitChunk();
}

DecompressSource::DecompressSource(IByteSource& input, CompressionAlgo algorithm, uint32_t chunkSize,
                                   uint64_t plaintextSize)
    : source(input), codec(CodecFactory::createCompressionCodec(algorithm)),
      limit(chunkSize), left(plaintextSize) {}

void DecompressSource::loadChunk() {
    auto exact = [&](void* dst, size_t size) {
        auto bytes = static_cast<char*>(dst);
        while (size) {
            auto n = source.read(bytes, size);
            if (!n) throw Error(ErrorCode::INTEGRITY, "压缩块截断");
            bytes += n;
            size -= n;
        }
    };
    uint32_t header[3]{};
    exact(header, sizeof(header));
    auto [length, stored, mode] = header;
    if (!length || length > limit || length > left || !stored || mode > 1 ||
        (mode ? stored >= length : stored != length)) {
        throw Error(ErrorCode::INTEGRITY, "压缩块头无效");
    }
    // 从上游逐段取数，避免按照未验证的声明长度直接分配内存。
    std::string body;
    while (body.size() < stored) {
        auto start = body.size();
        auto n = std::min<size_t>(65536, stored - start);
        body.resize(start + n);
        exact(body.data() + start, n);
    }
    if (mode) codec->decompressChunk(body, length, raw);
    else raw = std::move(body);
    offset = 0;
    left -= length;
}

size_t DecompressSource::read(void* buffer, size_t capacity) {
    if (!capacity) return 0;
    if (!buffer) throw Error(ErrorCode::INVALID_ARG, "解压缓冲区为空");
    if (offset == raw.size()) {
        if (!left) {
            char tail;
            if (source.read(&tail, 1)) throw Error(ErrorCode::INTEGRITY, "压缩流含尾随数据");
            return 0;
        }
        loadChunk();
    }
    auto n = std::min(capacity, raw.size() - offset);
    std::memcpy(buffer, raw.data() + offset, n);
    offset += n;
    return n;
}

} // namespace bm
