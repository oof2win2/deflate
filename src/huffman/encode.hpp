#pragma once

#include "../bitops/bitwriter.hpp"
#include "../lz77/shared.hpp"
#include "consts.hpp"
#include <array>
#include <cstdint>
#include <vector>

// reverse the low `width` bits of `value`. huffman codes are
// packed MSB-first on the wire, but BitWriter emits LSB-first
// (other stuff is LSB-first as well)
inline uint16_t reverse_bits(uint16_t value, int width) {
    uint16_t result = 0;
    for (int i = 0; i < width; i++) {
        result = static_cast<uint16_t>((result << 1) | (value & 1));
        value = static_cast<uint16_t>(value >> 1);
    }
    return result;
}

// rfc1951 3.2.2: build canonical Huffman codes from a bit-length table
// the returned codes are already bit-reversed, so they can be passed straight
// to BitWriter::writeBits.
inline std::vector<uint16_t> canonical_codes(const std::vector<uint8_t>& bit_lengths) {
    constexpr int MAX_BITS = 15;
    int bl_count[MAX_BITS + 1] = {};
    for (uint8_t len : bit_lengths)
        if (len > 0) bl_count[len]++;

    int next_code[MAX_BITS + 1] = {};
    int code = 0;
    for (int bits = 1; bits <= MAX_BITS; bits++) {
        code = (code + bl_count[bits - 1]) << 1;
        next_code[bits] = code;
    }

    std::vector<uint16_t> codes(bit_lengths.size(), 0);
    for (size_t n = 0; n < bit_lengths.size(); n++) {
        int len = bit_lengths[n];
        if (len != 0) {
            codes[n] = reverse_bits(next_code[len], len);
            next_code[len]++;
        }
    }
    return codes;
}

class BlockHuffmanEncoder {
public:
    BlockHuffmanEncoder(BitWriter& writer) : writer(writer) {
        // map each match length (3..258) to its length code (257..285)
        int cur_idx = 0;
        for (int len = 3; len <= 258; ++len) {
            if (cur_idx < 28 && len >= LENGTH_INFO[cur_idx + 1].base) {
                cur_idx++;
            }
            length_to_code[len].base = cur_idx + 257;
            length_to_code[len].extra_bits = LENGTH_INFO[cur_idx].extra_bits;
        }

        // map each distance (1..32768) to its distance code (0..29)
        int cur_dist_idx = 0;
        for (int dist = 1; dist <= 32768; ++dist) {
            if (cur_dist_idx < 29 && dist >= DIST_INFO[cur_dist_idx + 1].base) {
                cur_dist_idx++;
            }
            distance_to_code[dist].base = cur_dist_idx;
            distance_to_code[dist].extra_bits = DIST_INFO[cur_dist_idx].extra_bits;
        }

        build_fixed_codes();

        dist_freqs.fill(0);
        lit_len_freqs.fill(0);
    }

    void handle_symbol(LZ77Symbol s) {
        block_buffer.push_back(s);
        if (!s.is_match) {
            lit_len_freqs[s.literal]++;
            return;
        }
        LengthCode length_code = get_length_code(s);
        DistanceCode distance_code = get_distance_code(s);
        lit_len_freqs[length_code.base]++;
        dist_freqs[distance_code.base]++;
    }

    // write one DEFLATE block using fixed Huffman codes (BTYPE=01)
    // `is_final` controls the BFINAL bit.
    void flush(bool is_final) {
        writer.writeBits(is_final ? 1 : 0, 1);  // BFINAL
        writer.writeBits(0b01, 2);               // BTYPE = fixed Huffman

        for (LZ77Symbol s : block_buffer) {
            if (!s.is_match) {
                write_litlen(s.literal);
            } else {
                write_match(s);
            }
        }

        write_litlen(256);  // end of block

        block_buffer.clear();
        lit_len_freqs.fill(0);
        dist_freqs.fill(0);
    }

private:
    BitWriter& writer;
    std::vector<LZ77Symbol> block_buffer;

    // frequencies: gathered now, used later when we add dynamic Huffman
    std::array<uint32_t, HUFFMAN_VALUE_COUNT> lit_len_freqs{};
    std::array<uint32_t, HUFFMAN_LENGTH_COUNT> dist_freqs{};

    LengthCode length_to_code[259];        // indexed by match length 0..258
    DistanceCode distance_to_code[32769];  // indexed by distance 0..32768

    // fixed Huffman code tables (RFC 1951 3.2.6)
    uint16_t fixed_lit_codes[288];
    uint8_t fixed_lit_lengths[288];
    uint16_t fixed_dist_codes[30];
    uint8_t fixed_dist_lengths[30];

    void build_fixed_codes() {
        // lit/len: 0-143 -> 8, 144-255 -> 9, 256-279 -> 7, 280-287 -> 8
        // symbols 286-287 never occur but MUST participate in code construction,
        // so we build over all 288 symbols
        std::vector<uint8_t> lit_lengths(288);
        for (int i = 0; i <= 143; i++) lit_lengths[i] = 8;
        for (int i = 144; i <= 255; i++) lit_lengths[i] = 9;
        for (int i = 256; i <= 279; i++) lit_lengths[i] = 7;
        for (int i = 280; i <= 287; i++) lit_lengths[i] = 8;
        auto lit_codes = canonical_codes(lit_lengths);
        for (int i = 0; i < 288; i++) {
            fixed_lit_codes[i] = lit_codes[i];
            fixed_lit_lengths[i] = lit_lengths[i];
        }

        // distance: all 30 codes are 5 bits (codes 30-31 are unused and, since
        // they share length 5, don't shift the codes of 0-29).
        std::vector<uint8_t> dist_lengths(30, 5);
        auto dist_codes = canonical_codes(dist_lengths);
        for (int i = 0; i < 30; i++) {
            fixed_dist_codes[i] = dist_codes[i];
            fixed_dist_lengths[i] = 5;
        }
    }

    // emit a literal/length symbol's fixed Huffman code
    void write_litlen(uint16_t symbol) {
        writer.writeBits(fixed_lit_codes[symbol], fixed_lit_lengths[symbol]);
    }

    void write_match(LZ77Symbol s) {
        // length code (257-285) then its extra bits (LSB-first)
        LengthCode lc = length_to_code[s.length];
        write_litlen(lc.base);
        if (lc.extra_bits > 0) {
            uint16_t extra = static_cast<uint16_t>(s.length - LENGTH_INFO[lc.base - 257].base);
            writer.writeBits(extra, lc.extra_bits);
        }

        // distance code (0-29) then its extra bits (LSB-first)
        DistanceCode dc = distance_to_code[s.distance];
        writer.writeBits(fixed_dist_codes[dc.base], fixed_dist_lengths[dc.base]);
        if (dc.extra_bits > 0) {
            uint16_t extra = static_cast<uint16_t>(s.distance - DIST_INFO[dc.base].base);
            writer.writeBits(extra, dc.extra_bits);
        }
    }

    LengthCode get_length_code(LZ77Symbol symbol) {
        return length_to_code[symbol.length];
    }

    DistanceCode get_distance_code(LZ77Symbol symbol) {
        return distance_to_code[symbol.distance];
    }
};
