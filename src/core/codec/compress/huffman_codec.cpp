#include "huffman_codec.h"
#include "core/common/error.h"
#include <algorithm>

#include <cstring>
#include <queue>
#include <tuple>

namespace bm {
namespace {
using Frequencies = std::array<uint32_t, 256>;

struct Node {
    uint64_t weight;
    unsigned minimum;
    int parent = -1;
};

struct Code {
    uint64_t value{};
    unsigned length{};
};
using Codes = std::array<Code, 256>;

Frequencies countByteFrequencies(std::string_view input) {
    Frequencies frequencies{};
    for (unsigned char c : input) ++frequencies[c];
    return frequencies;
}

Codes buildHuffmanTree(const Frequencies& frequencies) {
    std::vector<Node> nodes;
    auto key = [&](int i) { return std::make_tuple(nodes[i].weight, nodes[i].minimum, i); };
    auto later = [&](int a, int b) { return key(a) > key(b); };
    std::priority_queue<int, std::vector<int>, decltype(later)> heap(later);
    for (unsigned c = 0; c < 256; ++c) {
        if (frequencies[c]) {
            nodes.push_back({frequencies[c], c});
            heap.push(int(nodes.size() - 1));
        }
    }
    auto leaves = nodes.size();
    while (heap.size() > 1) {
        int a = heap.top();
        heap.pop();
        int b = heap.top();
        heap.pop();
        int parent = int(nodes.size());
        nodes[a].parent = nodes[b].parent = parent;
        nodes.push_back({nodes[a].weight + nodes[b].weight, std::min(nodes[a].minimum, nodes[b].minimum)});
        heap.push(parent);
    }
    Codes codes{};
    for (int i = 0; i < int(leaves); ++i) {
        unsigned depth = 0;
        for (int j = i; nodes[j].parent >= 0; j = nodes[j].parent) ++depth;
        codes[nodes[i].minimum].length = std::max(1u, depth);
    }
    return codes;
}

Codes generateCanonicalCodes(const Frequencies& frequencies) {
    auto codes = buildHuffmanTree(frequencies);
    std::vector<std::pair<unsigned, unsigned>> order;
    for (unsigned i = 0; i < 256; ++i) {
        if (codes[i].length) order.emplace_back(codes[i].length, i);
    }
    std::sort(order.begin(), order.end());
    uint64_t next = 0;
    unsigned previous = 0;
    for (auto [length, symbol] : order) {
        // 分块大小为 uint32，合法频率之和限制了最大树深。
        if (length >= 64) throw Error(ErrorCode::INTEGRITY, "Huffman 码长越界");
        next <<= length - previous;
        codes[symbol].value = next++;
        previous = length;
    }
    return codes;
}

constexpr size_t prefix = sizeof(Frequencies) + sizeof(uint64_t);
static_assert(prefix == 1032);

void require(bool valid) {
    if (!valid) throw Error(ErrorCode::INTEGRITY, "Huffman 频率表、位数或编码无效");
}
} // namespace

CompressionResult HuffmanCodec::compressChunk(std::string_view input, std::string& output) const {
    require(input.size() <= UINT32_MAX);
    auto frequencies = countByteFrequencies(input);
    auto codes = generateCanonicalCodes(frequencies);
    output.assign(prefix, 0);
    std::memcpy(output.data(), frequencies.data(), sizeof(frequencies));
    uint64_t bits = 0;
    for (unsigned char c : input) {
        auto code = codes[c];
        for (unsigned j = code.length; j; --j) {
            if (!(bits % 8)) output.push_back(0);
            if ((code.value >> (j - 1)) & 1) output.back() |= static_cast<char>(128u >> (bits % 8));
            ++bits;
        }
    }
    std::memcpy(output.data() + sizeof(frequencies), &bits, sizeof(bits));
    return {output.size() < input.size(), output.size()};
}

void HuffmanCodec::decompressChunk(std::string_view input, uint32_t expected, std::string& output) const {
    require(input.size() >= prefix);
    Frequencies frequencies{};
    uint64_t bits{};
    std::memcpy(frequencies.data(), input.data(), sizeof(frequencies));
    std::memcpy(&bits, input.data() + sizeof(frequencies), sizeof(bits));
    input.remove_prefix(prefix);
    uint64_t total = 0;
    for (auto n : frequencies) total += n;
    require(total == expected && bits / 8 + (bits % 8 != 0) == input.size());
    auto codes = generateCanonicalCodes(frequencies);
    struct Branch {
        int child[2]{-1, -1};
        int symbol = -1;
    };
    std::vector<Branch> tree(1);
    uint64_t needed = 0;
    for (int c = 0; c < 256; ++c) {
        auto code = codes[c];
        if (!code.length) continue;
        needed += uint64_t(frequencies[c]) * code.length;
        int node = 0;
        for (unsigned j = code.length; j; --j) {
            auto bit = (code.value >> (j - 1)) & 1;
            if (tree[node].child[bit] < 0) {
                tree[node].child[bit] = int(tree.size());
                tree.emplace_back();
            }
            node = tree[node].child[bit];
        }
        tree[node].symbol = c;
    }
    require(needed == bits);
    output.clear();
    int node = 0;
    for (uint64_t i = 0; i < bits; ++i) {
        node = tree[node].child[(uint8_t(input[i / 8]) >> (7 - i % 8)) & 1];
        require(node >= 0);
        auto c = tree[node].symbol;
        if (c >= 0) {
            require(frequencies[c] > 0);
            --frequencies[c];
            output += static_cast<char>(c);
            node = 0;
        }
    }
    require(!node && output.size() == expected);
}

} // namespace bm
