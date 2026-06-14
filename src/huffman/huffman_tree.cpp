#include "huffman_tree.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

struct HuffmanNode {
    uint32_t freq;
    uint16_t value; // the symbol this leaf represents (only meaningful if is_leaf)

    bool is_leaf;

    // indices into the pool
    uint16_t left;
    uint16_t right;
};

// walk the tree from `idx` and write each leaf's depth (= code length)
// into bit_lengths.
static void assign_depths(const std::vector<HuffmanNode>& pool, uint16_t idx,
                          uint8_t depth, std::vector<uint8_t>& bit_lengths) {
    const HuffmanNode& node = pool[idx];
    if (node.is_leaf) {
        // A single-symbol tree has its only leaf at the root (depth 0),
        // but a Huffman code must use at least 1 bit.
        bit_lengths[node.value] = depth == 0 ? 1 : depth;
        return;
    }
    assign_depths(pool, node.left,  depth + 1, bit_lengths);
    assign_depths(pool, node.right, depth + 1, bit_lengths);
}

// build a Huffman tree from a frequency array and return the code length
// assigned to each symbol. symbols with freq 0 are left out of the alphabet
// (length 0)
//
// TODO: this does NOT yet cap code lengths at DEFLATE's 15-bit maximum.
// inputs can produce codes longer than 15 bits, which must be
// fixed with a length-limiting pass before this is DEFLATE-compliant.
std::vector<uint8_t> build_huffman_tree(const uint32_t* freqs, uint16_t num_symbols) {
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
        heap.push_back(static_cast<uint16_t>(pool.size() - 1));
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
        heap.push_back(static_cast<uint16_t>(pool.size() - 1));
        std::push_heap(heap.begin(), heap.end(), cmp);
    }

    // the last node standing is the root
    assign_depths(pool, heap.front(), 0, bit_lengths);
    return bit_lengths;
}
