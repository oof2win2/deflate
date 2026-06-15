#include "huffman_tree.hpp"
#include "consts.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

struct HuffmanNode {
    uint32_t freq;
    uint16_t value;   // the symbol this leaf represents (leaves only)
    bool is_leaf;
    uint16_t left;    // pool indices (internal nodes only)
    uint16_t right;
};

// Walk the tree from `idx`, assigning each leaf its depth as a code length.
// Depths beyond `max_length` are clamped to `max_length`; the clamped length
// distribution is accumulated in `bl_count` for the length-limiting fix.
static void assign_depths(const std::vector<HuffmanNode>& pool, uint16_t idx,
                          uint8_t depth, uint8_t max_length,
                          std::vector<uint8_t>& bit_lengths,
                          std::array<int, HUFFMAN_MAX_BITS + 1>& bl_count) {
    const HuffmanNode& node = pool[idx];
    if (node.is_leaf) {
        // A single-symbol tree has its only leaf at the root (depth 0),
        // but a Huffman code must use at least 1 bit.
        uint8_t len = depth == 0 ? 1 : depth;
        if (len > max_length) len = max_length;
        bit_lengths[node.value] = len;
        bl_count[len]++;
        return;
    }
    assign_depths(pool, node.left, depth + 1, max_length, bit_lengths, bl_count);
    assign_depths(pool, node.right, depth + 1, max_length, bit_lengths, bl_count);
}

// Build a Huffman tree from a frequency array and return the (length-limited)
// code length assigned to each symbol. Symbols with freq 0 are left out of the
// alphabet (length 0).
std::vector<uint8_t> build_huffman_tree(const uint32_t* freqs, uint16_t num_symbols,
                                        uint8_t max_length) {
    if (max_length > HUFFMAN_MAX_BITS) max_length = HUFFMAN_MAX_BITS;

    std::vector<HuffmanNode> pool;
    std::vector<uint16_t> heap;

    // STL heaps put the GREATEST element (per the comparator) at front().
    // pool[a].freq > pool[b].freq means "a is greater when a has higher freq",
    // so front() ends up being the LOWEST-freq node -> min-heap.
    auto cmp = [&](uint16_t a, uint16_t b) {
        return pool[a].freq > pool[b].freq;
    };

    // one leaf per symbol that actually occurs
    for (uint16_t i = 0; i < num_symbols; i++) {
        if (freqs[i] == 0) continue;
        pool.push_back(HuffmanNode{ freqs[i], i, true, 0, 0 });
        heap.push_back(pool.size() - 1);
        std::push_heap(heap.begin(), heap.end(), cmp);
    }

    std::vector<uint8_t> bit_lengths(num_symbols, 0);

    // nothing to code if empty
    if (heap.empty()) return bit_lengths;

    // repeatedly merge the two least-frequent nodes
    while (heap.size() > 1) {
        std::pop_heap(heap.begin(), heap.end(), cmp);
        uint16_t first = heap.back();
        heap.pop_back();

        std::pop_heap(heap.begin(), heap.end(), cmp);
        uint16_t second = heap.back();
        heap.pop_back();

        pool.push_back(HuffmanNode{
            pool[first].freq + pool[second].freq,
            UINT16_MAX,
            false,
            first,
            second
        });
        heap.push_back(pool.size() - 1);
        std::push_heap(heap.begin(), heap.end(), cmp);
    }

    // the last node standing is the root; assign (clamped) depths
    std::array<int, HUFFMAN_MAX_BITS + 1> bl_count{};
    assign_depths(pool, heap.front(), 0, max_length, bit_lengths, bl_count);

    // Clamping codes down to max_length can over-subscribe the alphabet
    // (Kraft sum > 1). Quantify the excess on a scale where 2^-max_length is
    // one unit, so a valid complete code has kraft_scaled == 2^max_length.
    //
    // A single-symbol (or empty) alphabet is *incomplete* (Kraft sum < 1),
    // giving a negative excess; we leave it as-is since DEFLATE callers are
    // responsible for guaranteeing at least two codes for a complete tree.
    int64_t kraft_scaled = 0;
    for (int b = 1; b <= max_length; b++)
        kraft_scaled += bl_count[b] << (max_length - b);
    int64_t excess = kraft_scaled - (int64_t{1} << max_length);

    if (excess <= 0) return bit_lengths;  // within the limit, or an incomplete alphabet

    // Length-limiting fix: each rotation moves one leaf from a shorter length
    // down by one level (and frees up room at max_length). Every rotation lowers
    // the scaled Kraft sum by exactly 1, so after `excess` rotations the code is
    // complete again. This is the same rotation zlib's gen_bitlen() performs;
    // terminating on the Kraft excess (rather than a clamped-node count) makes it
    // correct for arbitrary alphabets and caps. The invariant
    //   bl_count[max_length] - excess == (initial value) >= 0
    // holds throughout, so bl_count never goes negative.
    while (excess > 0) {
        int bits = max_length - 1;
        while (bits > 0 && bl_count[bits] == 0) --bits;
        bl_count[bits]--;
        bl_count[bits + 1] += 2;
        bl_count[max_length]--;
        --excess;
    }

    // The clamped length distribution is now a valid complete code. Reassign it
    // to symbols, giving the shortest codes to the most frequent symbols
    // (matching zlib's frequency-ordered reconstruction).
    std::vector<std::pair<uint32_t, uint16_t>> present;  // (freq, symbol)
    for (uint16_t i = 0; i < num_symbols; i++)
        if (freqs[i] > 0) present.emplace_back(freqs[i], i);
    std::sort(present.begin(), present.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first > b.first;  // higher freq first
        return a.second < b.second;                        // deterministic ties
    });

    size_t idx = 0;
    for (int bits = 1; bits <= max_length; bits++) {
        for (int k = 0; k < bl_count[bits] && idx < present.size(); k++) {
            bit_lengths[present[idx++].second] = bits;
        }
    }
    return bit_lengths;
}

HuffmanTable build_huffman_table(const uint32_t* freqs, size_t num_symbols,
                                 uint8_t max_bits) {
    auto bit_lengths = build_huffman_tree(
        freqs, num_symbols, max_bits);

    // canonical codes (MSB-first), RFC 1951 §3.2.2
    int bl_count[HUFFMAN_MAX_BITS + 1] = {};
    for (uint8_t len : bit_lengths)
        if (len > 0) bl_count[len]++;

    int next_code[HUFFMAN_MAX_BITS + 1] = {};
    int code = 0;
    for (int bits = 1; bits <= HUFFMAN_MAX_BITS; bits++) {
        code = (code + bl_count[bits - 1]) << 1;
        next_code[bits] = code;
    }

    std::vector<uint16_t> codes(num_symbols, 0);
    for (size_t n = 0; n < num_symbols; n++) {
        int len = bit_lengths[n];
        if (len != 0) codes[n] = next_code[len]++;
    }

    return HuffmanTable{ std::move(bit_lengths), std::move(codes) };
}
