#include "core/codec/compress/rle_codec.h"
#include <chrono>
#include <iostream>

int main() {
    bm::RleCodec codec;
    std::string input(1048576, 'A'), compressed, output;
    for (size_t i = 0; i < input.size(); i += 32) input[i] = 'B';
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 512; ++i) {
        codec.compressChunk(input, compressed);
        codec.decompressChunk(compressed, static_cast<uint32_t>(input.size()), output);
        if (output != input) return 1;
    }
    auto elapsed = std::chrono::steady_clock::now() - start;
    std::cout << compressed.size() << " bytes, "
              << std::chrono::duration<double>(elapsed).count() << " s\n";
}
