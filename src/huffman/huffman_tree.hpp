#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>

struct HuffmanTable {
    // bit_lengths[i] = number of bits in the code for symbol i (0 = not in alphabet)
    std::vector<uint8_t> bit_lengths;
    // codes[i] = the canonical Huffman code for symbol i (only valid if bit_lengths[i] > 0)
    std::vector<uint16_t> codes;
};

// build a canonical Huffman table from a frequency array.
//   freqs:      frequency count per symbol
//   num_symbols: size of the alphabet (286 for lit/len, 30 for distance)
//   max_bits:   maximum allowed code length (15 for lit/len and distance)
HuffmanTable build_huffman_table(const uint32_t* freqs, size_t num_symbols,
                                 uint8_t max_bits = 15);

// build a Huffman tree from symbol frequencies and return the code length
// assigned to each symbol. Symbols with frequency 0 are excluded from the
// alphabet (their entry is 0).
//
// TODO: this does not yet cap code lengths at DEFLATE's 15-bit maximum.
std::vector<uint8_t> build_huffman_tree(const uint32_t* freqs, uint16_t num_symbols);
