#pragma once

#include "core/codec/codec.h"
#include "core/common/byte_stream.h"

namespace bm {

class EncryptSink final : public IByteSink {
public:
    EncryptSink(IByteSink& target, std::unique_ptr<Cipher> strategy)
        : next(target), cipher(std::move(strategy)) {}
    void write(const void* data, size_t size) override;
    void finish();

private:
    IByteSink& next;
    std::unique_ptr<Cipher> cipher;
    std::array<unsigned char, 65552> buffer{};
};

class DecryptSource final : public IByteSource {
public:
    DecryptSource(IByteSource& input, std::unique_ptr<Cipher> strategy)
        : source(input), cipher(std::move(strategy)) {}
    ~DecryptSource() override;
    size_t read(void* buffer, size_t capacity) override;

private:
    IByteSource& source;
    std::unique_ptr<Cipher> cipher;
    std::array<unsigned char, 65536> stored{};
    std::array<unsigned char, 65552> plain{};
    size_t begin{}, end{};
    bool ended{};
};

} // namespace bm
