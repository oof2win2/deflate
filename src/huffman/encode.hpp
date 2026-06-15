#pragma once

#include "../bitops/bitwriter.hpp"
#include "../lz77/shared.hpp"
#include "consts.hpp"
#include "huffman_tree.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

// reverse the low `width` bits of `value`. huffman codes are
// packed MSB-first on the wire, but BitWriter emits LSB-first
// (other stuff is LSB-first as well)
inline uint16_t reverse_bits(uint16_t value, int width) {
    uint16_t result = 0;
    for (int i = 0; i < width; i++) {
        result = (result << 1) | (value & 1);
        value = value >> 1;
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

    // write one DEFLATE block using dynamic Huffman codes (BTYPE=10).
    // the code trees are derived from the symbol frequencies gathered in
    // handle_symbol(). `is_final` controls the BFINAL bit.
    void flush_dynamic(bool is_final) {
        // EOB (256) is always emitted exactly once per block but is never
        // counted by handle_symbol, so account for it before building trees.
        lit_len_freqs[256] = std::max(lit_len_freqs[256], 1u);

        // Build length-limited code lengths, guaranteeing >= 2 codes per tree
        // so each alphabet is a complete prefix code (zlib forces this too).
        auto litlen_lengths = build_deflate_lengths(lit_len_freqs.data(), HUFFMAN_VALUE_COUNT, 15);
        auto dist_lengths   = build_deflate_lengths(dist_freqs.data(), HUFFMAN_LENGTH_COUNT, 15);

        // HLIT = number of lit/len codes - 257; must include EOB (>= 257).
        int num_litlen = 257;
        for (int i = HUFFMAN_VALUE_COUNT - 1; i >= 0; i--)
            if (litlen_lengths[i] != 0) { num_litlen = std::max(num_litlen, i + 1); break; }
        // HDIST = number of distance codes - 1; at least 1.
        int num_dist = 1;
        for (int i = HUFFMAN_LENGTH_COUNT - 1; i >= 0; i--)
            if (dist_lengths[i] != 0) { num_dist = std::max(num_dist, i + 1); break; }

        // The literal/length and distance code lengths are concatenated and
        // run-length encoded together (RFC 1951 §3.2.7).
        std::vector<uint8_t> combined;
        combined.reserve(num_litlen + num_dist);
        combined.insert(combined.end(), litlen_lengths.begin(), litlen_lengths.begin() + num_litlen);
        combined.insert(combined.end(), dist_lengths.begin(), dist_lengths.begin() + num_dist);
        auto tokens = rle_code_lengths(combined);

        // Frequency-count the code-length symbols and build their Huffman tree
        // (code-length codes are capped at 7 bits, RFC 1951 §3.2.7).
        uint32_t cl_freqs[19] = {};
        for (const auto& t : tokens) cl_freqs[t.symbol]++;
        auto cl_lengths = build_deflate_lengths(cl_freqs, 19, 7);
        auto cl_codes = canonical_codes(cl_lengths);  // bit-reversed for BitWriter

        // HCLEN: only emit code-length-code lengths up to the last non-zero one,
        // in the permuted order; always at least 4.
        int num_cl = 4;
        for (int i = 18; i >= 0; i--)
            if (cl_lengths[CODE_LENGTH_ORDER[i]] != 0) { num_cl = std::max(num_cl, i + 1); break; }

        // --- emit the block ---
        writer.writeBits(is_final ? 1 : 0, 1);   // BFINAL
        writer.writeBits(0b10, 2);               // BTYPE = dynamic
        writer.writeBits(num_litlen - 257, 5);   // HLIT
        writer.writeBits(num_dist - 1, 5);       // HDIST
        writer.writeBits(num_cl - 4, 4);         // HCLEN
        for (int i = 0; i < num_cl; i++)
            writer.writeBits(cl_lengths[CODE_LENGTH_ORDER[i]], 3);

        // the run-length-encoded code-length sequence
        for (const auto& t : tokens) {
            writer.writeBits(cl_codes[t.symbol], cl_lengths[t.symbol]);
            if (t.symbol == 16) writer.writeBits(t.extra, 2);
            else if (t.symbol == 17) writer.writeBits(t.extra, 3);
            else if (t.symbol == 18) writer.writeBits(t.extra, 7);
        }

        // the compressed data, using the dynamic trees
        auto litlen_codes = canonical_codes(litlen_lengths);
        auto dist_codes = canonical_codes(dist_lengths);
        for (LZ77Symbol s : block_buffer) {
            if (!s.is_match) {
                writer.writeBits(litlen_codes[s.literal], litlen_lengths[s.literal]);
            } else {
                write_match_dynamic(s, litlen_codes, litlen_lengths, dist_codes, dist_lengths);
            }
        }
        writer.writeBits(litlen_codes[256], litlen_lengths[256]);  // end of block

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
            uint16_t extra = s.length - LENGTH_INFO[lc.base - 257].base;
            writer.writeBits(extra, lc.extra_bits);
        }

        // distance code (0-29) then its extra bits (LSB-first)
        DistanceCode dc = distance_to_code[s.distance];
        writer.writeBits(fixed_dist_codes[dc.base], fixed_dist_lengths[dc.base]);
        if (dc.extra_bits > 0) {
            uint16_t extra = s.distance - DIST_INFO[dc.base].base;
            writer.writeBits(extra, dc.extra_bits);
        }
    }

    LengthCode get_length_code(LZ77Symbol symbol) {
        return length_to_code[symbol.length];
    }

    DistanceCode get_distance_code(LZ77Symbol symbol) {
        return distance_to_code[symbol.distance];
    }

    // -- dynamic huffman helpers --

    // the order in which code-length-code lengths are transmitted rfc1951 3.2.7
    static constexpr int CODE_LENGTH_ORDER[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };

    // one run-length-encoded code-length symbol rfc1951 3.2.7
    //   symbol 0..15: a literal code length (extra unused)
    //   symbol 16:    copy the previous length 3..6 times (extra = count - 3)
    //   symbol 17:    run of 3..10 zeros               (extra = count - 3)
    //   symbol 18:    run of 11..138 zeros             (extra = count - 11)
    struct CodeLengthToken {
        uint8_t symbol;
        uint8_t extra;
    };

    // build length-limited code lengths for a DEFLATE alphabet, making sure at
    // least two symbols are present so the resulting code is complete. when the
    // caller's frequencies contain fewer than two symbols, dummy codes are added
    // at the lowest indices (matching zlib's behaviour)
    static std::vector<uint8_t> build_deflate_lengths(const uint32_t* freqs, size_t count,
                                                      uint8_t max_len) {
        std::vector<uint32_t> f(freqs, freqs + count);
        int present = 0;
        for (uint32_t x : f) if (x > 0) ++present;
        for (size_t i = 0; present < 2 && i < count; i++) {
            if (f[i] == 0) { f[i] = 1; ++present; }
        }
        return build_huffman_tree(f.data(), count, max_len);
    }

    // run-length encode a code-length sequence into the code-length alphabet.
    static std::vector<CodeLengthToken> rle_code_lengths(const std::vector<uint8_t>& lengths) {
        std::vector<CodeLengthToken> out;
        size_t i = 0;
        while (i < lengths.size()) {
            uint8_t val = lengths[i];
            size_t run = 1;
            while (i + run < lengths.size() && lengths[i + run] == val) ++run;
            size_t count = run;

            if (val == 0) {
                while (count >= 11) {
                    size_t c = std::min(count, size_t{138});
                    out.push_back({18, static_cast<uint8_t>(c - 11)});
                    count -= c;
                }
                while (count >= 3) {
                    size_t c = std::min(count, size_t{10});
                    out.push_back({17, static_cast<uint8_t>(c - 3)});
                    count -= c;
                }
                while (count > 0) { out.push_back({0, 0}); --count; }
            } else {
                // emit the value once, then fold the rest into copy-previous runs
                out.push_back({val, 0});
                --count;
                while (count >= 3) {
                    size_t c = std::min(count, size_t{6});
                    out.push_back({16, static_cast<uint8_t>(c - 3)});
                    count -= c;
                }
                while (count > 0) { out.push_back({val, 0}); --count; }
            }
            i += run;
        }
        return out;
    }

    // emit a length/distance pair using the dynamic Huffman tables
    void write_match_dynamic(LZ77Symbol s,
                             const std::vector<uint16_t>& litlen_codes,
                             const std::vector<uint8_t>& litlen_lengths,
                             const std::vector<uint16_t>& dist_codes,
                             const std::vector<uint8_t>& dist_lengths) {
        LengthCode lc = length_to_code[s.length];
        writer.writeBits(litlen_codes[lc.base], litlen_lengths[lc.base]);
        if (lc.extra_bits > 0) {
            uint16_t extra = s.length - LENGTH_INFO[lc.base - 257].base;
            writer.writeBits(extra, lc.extra_bits);
        }

        DistanceCode dc = distance_to_code[s.distance];
        writer.writeBits(dist_codes[dc.base], dist_lengths[dc.base]);
        if (dc.extra_bits > 0) {
            uint16_t extra = s.distance - DIST_INFO[dc.base].base;
            writer.writeBits(extra, dc.extra_bits);
        }
    }
};
