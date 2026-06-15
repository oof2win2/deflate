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
        emit_fixed(is_final);
        finish_block();
    }

    // write one DEFLATE block using dynamic Huffman codes (BTYPE=10).
    // the code trees are derived from the symbol frequencies gathered in
    // handle_symbol(). `is_final` controls the BFINAL bit.
    void flush_dynamic(bool is_final) {
        lit_len_freqs[256] = std::max(lit_len_freqs[256], 1u);  // EOB
        DynamicPlan plan = prepare_dynamic();
        emit_dynamic(plan, is_final);
        finish_block();
    }

    // write one final DEFLATE block choosing the cheapest of fixed, dynamic, and
    // stored (BTYPE=00) encodings — the same comparison zlib's _tr_flush_block
    // makes. `raw`/`raw_len` are the uncompressed bytes the block covers (needed
    // only for the stored option). stored is only available when raw_len <=
    // 65535 (a single stored block's LEN field is 16-bit); larger inputs rely on
    // fixed/dynamic (multi-block support is tracked in TODO.md 9b).
    void flush_best(bool is_final, const uint8_t* raw, size_t raw_len) {
        lit_len_freqs[256] = std::max(lit_len_freqs[256], 1u);  // EOB always emitted

        DynamicPlan plan = prepare_dynamic();
        size_t extra = compute_extra_bits();

        // total byte cost of each option, all including the 3-bit block header
        // (+7 then /8 rounds up to whole bytes).
        size_t fix_bytes  = (3 + compute_fixed_bits() + extra + 7) / 8;
        size_t dyn_bytes  = (3 + plan.data_bits + extra + plan.header_bits + 7) / 8;
        size_t store_bytes = raw_len + 5;   // 1B (header+align) + 4B LEN/NLEN + data
        bool can_store = (raw_len <= 65535);

        if (can_store && store_bytes <= fix_bytes && store_bytes <= dyn_bytes) {
            emit_stored(raw, raw_len, is_final);
        } else if (fix_bytes <= dyn_bytes) {
            emit_fixed(is_final);          // tie -> fixed (no tree to transmit)
        } else {
            emit_dynamic(plan, is_final);
        }
        finish_block();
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

    // emit the block data (no header, no cleanup) using fixed Huffman codes.
    void emit_fixed(bool is_final) {
        writer.writeBits(is_final ? 1 : 0, 1);  // BFINAL
        writer.writeBits(0b01, 2);               // BTYPE = fixed Huffman
        for (LZ77Symbol s : block_buffer) {
            if (!s.is_match) write_litlen(s.literal);
            else write_match(s);
        }
        write_litlen(256);  // end of block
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

    // -- block-type selection machinery (fixed / dynamic / stored) --

    // everything needed to emit (or cost) a dynamic block, prepared once so the
    // fixed-vs-dynamic-vs-stored comparison and the actual emit share one build.
    struct DynamicPlan {
        std::vector<uint8_t>  litlen_lengths;
        std::vector<uint8_t>  dist_lengths;
        std::vector<uint16_t> litlen_codes;   // bit-reversed for BitWriter
        std::vector<uint16_t> dist_codes;
        std::vector<CodeLengthToken> tokens;  // RLE'd code-length sequence
        std::vector<uint8_t>  cl_lengths;     // code-length-code lengths
        std::vector<uint16_t> cl_codes;
        int num_litlen;
        int num_dist;
        int num_cl;
        size_t data_bits;    // Σ freq·code_length (excludes length/distance extra bits)
        size_t header_bits;  // HLIT/HDIST/HCLEN + code-length-code lengths + RLE stream
    };

    // build the dynamic trees + RLE + code-length tree and cost them, without
    // emitting anything. assumes lit_len_freqs[256] already accounts for EOB.
    DynamicPlan prepare_dynamic() {
        DynamicPlan p{};
        p.litlen_lengths = build_deflate_lengths(lit_len_freqs.data(), HUFFMAN_VALUE_COUNT, 15);
        p.dist_lengths   = build_deflate_lengths(dist_freqs.data(), HUFFMAN_LENGTH_COUNT, 15);

        // HLIT = number of lit/len codes - 257; must include EOB (>= 257).
        p.num_litlen = 257;
        for (int i = HUFFMAN_VALUE_COUNT - 1; i >= 0; i--)
            if (p.litlen_lengths[i] != 0) { p.num_litlen = std::max(p.num_litlen, i + 1); break; }
        // HDIST = number of distance codes - 1; at least 1.
        p.num_dist = 1;
        for (int i = HUFFMAN_LENGTH_COUNT - 1; i >= 0; i--)
            if (p.dist_lengths[i] != 0) { p.num_dist = std::max(p.num_dist, i + 1); break; }

        // concatenate lit/len + distance code lengths and RLE them together
        std::vector<uint8_t> combined;
        combined.reserve(p.num_litlen + p.num_dist);
        combined.insert(combined.end(), p.litlen_lengths.begin(), p.litlen_lengths.begin() + p.num_litlen);
        combined.insert(combined.end(), p.dist_lengths.begin(), p.dist_lengths.begin() + p.num_dist);
        p.tokens = rle_code_lengths(combined);

        // code-length Huffman tree (capped at 7 bits, RFC 1951 §3.2.7)
        uint32_t cl_freqs[19] = {};
        for (const auto& t : p.tokens) cl_freqs[t.symbol]++;
        p.cl_lengths = build_deflate_lengths(cl_freqs, 19, 7);
        p.cl_codes = canonical_codes(p.cl_lengths);

        // HCLEN: emit up to the last non-zero code-length-code length, >= 4.
        p.num_cl = 4;
        for (int i = 18; i >= 0; i--)
            if (p.cl_lengths[CODE_LENGTH_ORDER[i]] != 0) { p.num_cl = std::max(p.num_cl, i + 1); break; }

        p.litlen_codes = canonical_codes(p.litlen_lengths);
        p.dist_codes   = canonical_codes(p.dist_lengths);

        // cost the data: Σ freq·code_length (extra bits added by the caller)
        p.data_bits = 0;
        for (size_t i = 0; i < HUFFMAN_VALUE_COUNT; i++)
            p.data_bits += size_t(lit_len_freqs[i]) * p.litlen_lengths[i];
        for (size_t i = 0; i < HUFFMAN_LENGTH_COUNT; i++)
            p.data_bits += size_t(dist_freqs[i]) * p.dist_lengths[i];

        // cost the header: 5 (HLIT) + 5 (HDIST) + 4 (HCLEN) + 3·num_cl code-length
        // lengths + the RLE'd sequence (codes + their extra bits)
        p.header_bits = 5 + 5 + 4 + size_t(3) * p.num_cl;
        for (const auto& t : p.tokens) {
            p.header_bits += p.cl_lengths[t.symbol];
            if (t.symbol == 16) p.header_bits += 2;
            else if (t.symbol == 17) p.header_bits += 3;
            else if (t.symbol == 18) p.header_bits += 7;
        }
        return p;
    }

    // emit a dynamic block from a prepared plan (no cleanup).
    void emit_dynamic(const DynamicPlan& p, bool is_final) {
        writer.writeBits(is_final ? 1 : 0, 1);   // BFINAL
        writer.writeBits(0b10, 2);               // BTYPE = dynamic
        writer.writeBits(p.num_litlen - 257, 5);  // HLIT
        writer.writeBits(p.num_dist - 1, 5);      // HDIST
        writer.writeBits(p.num_cl - 4, 4);        // HCLEN
        for (int i = 0; i < p.num_cl; i++)
            writer.writeBits(p.cl_lengths[CODE_LENGTH_ORDER[i]], 3);

        for (const auto& t : p.tokens) {
            writer.writeBits(p.cl_codes[t.symbol], p.cl_lengths[t.symbol]);
            if (t.symbol == 16) writer.writeBits(t.extra, 2);
            else if (t.symbol == 17) writer.writeBits(t.extra, 3);
            else if (t.symbol == 18) writer.writeBits(t.extra, 7);
        }

        for (LZ77Symbol s : block_buffer) {
            if (!s.is_match) {
                writer.writeBits(p.litlen_codes[s.literal], p.litlen_lengths[s.literal]);
            } else {
                write_match_dynamic(s, p.litlen_codes, p.litlen_lengths, p.dist_codes, p.dist_lengths);
            }
        }
        writer.writeBits(p.litlen_codes[256], p.litlen_lengths[256]);  // end of block
    }

    // emit a stored (uncompressed) block. the block header is 3 bits, then the
    // stream is byte-aligned, then LEN/NLEN (little-endian) and the raw bytes.
    void emit_stored(const uint8_t* raw, size_t raw_len, bool is_final) {
        writer.writeBits(is_final ? 1 : 0, 1);  // BFINAL
        writer.writeBits(0b00, 2);               // BTYPE = stored
        writer.alignToByte();
        uint16_t len  = static_cast<uint16_t>(raw_len);
        uint16_t nlen = static_cast<uint16_t>(~len);
        writer.writeBits(len, 16);   // LSB-first -> little-endian on the wire
        writer.writeBits(nlen, 16);
        for (size_t i = 0; i < raw_len; i++) writer.writeBits(raw[i], 8);
    }

    // Σ freq·fixed_code_length for lit/len + distance (excludes extra bits).
    size_t compute_fixed_bits() const {
        size_t bits = 0;
        for (size_t i = 0; i < HUFFMAN_VALUE_COUNT; i++)
            bits += size_t(lit_len_freqs[i]) * fixed_lit_lengths[i];
        for (size_t i = 0; i < HUFFMAN_LENGTH_COUNT; i++)
            bits += size_t(dist_freqs[i]) * fixed_dist_lengths[i];
        return bits;
    }

    // total length/distance extra bits across all matches in the block.
    size_t compute_extra_bits() const {
        size_t extra = 0;
        for (LZ77Symbol s : block_buffer) {
            if (!s.is_match) continue;
            extra += length_to_code[s.length].extra_bits;
            extra += distance_to_code[s.distance].extra_bits;
        }
        return extra;
    }

    // reset per-block state for the next block.
    void finish_block() {
        block_buffer.clear();
        lit_len_freqs.fill(0);
        dist_freqs.fill(0);
    }
};
