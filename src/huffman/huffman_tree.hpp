#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// A canonical Huffman code table built from symbol frequencies.
struct HuffmanTable {
  // bit_lengths[i] = number of bits in the code for symbol i (0 = absent).
  std::vector<uint8_t> bit_lengths;
  // codes[i] = the canonical Huffman code for symbol i, MSB-first
  // (RFC 1951 §3.2.2 on-wire order). Only valid where bit_lengths[i] > 0.
  std::vector<uint16_t> codes;
};

// Build a Huffman tree from symbol frequencies and return the code length
// assigned to each symbol. Symbols with frequency 0 are excluded (length 0).
//
// `max_length` caps the longest code (15 for literal/length and distance
// alphabets, 7 for the code-length alphabet) as required by DEFLATE. When the
// unconstrained optimal tree would exceed the cap, a zlib-style length-limiting
// pass redistributes the code lengths so every code stays within the limit
// while keeping the alphabet a complete prefix code.
//
// Note: when fewer than two symbols are present the result is an *incomplete*
// code (e.g. a single symbol gets length 1). DEFLATE needs complete codes, so
// callers must ensure at least two non-zero frequencies themselves (see how the
// dynamic encoder forces dummy codes).
std::vector<uint8_t> build_huffman_tree(const uint32_t *freqs,
                                        uint16_t num_symbols,
                                        uint8_t max_length = 15);

// Convenience wrapper: length-limited code lengths plus their canonical codes.
HuffmanTable build_huffman_table(const uint32_t *freqs, size_t num_symbols,
                                 uint8_t max_bits = 15);
