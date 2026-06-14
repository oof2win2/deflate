#pragma once

#include "../bitops/bitreader.hpp"
#include "consts.hpp"
#include <cstdint>
#include <stdexcept>
#include <vector>

// Canonical Huffman decoder built from per-symbol code lengths (RFC 1951 3.2.2).
// Reads codes MSB-first (their on-wire order) bit by bit and looks them up.
class HuffmanDecoder {
public:
    static constexpr int MAXBITS = 15;

    explicit HuffmanDecoder(const std::vector<uint8_t>& lengths) {
        for (uint8_t length : lengths) {
            if (length > MAXBITS) throw std::runtime_error("code length > 15");
            this->codes_of_length[length]++;
        }
        this->codes_of_length[0] = 0;  // length 0 means the symbol is absent

        // first_code[length] = smallest canonical code value of that length
        int next_code = 0;
        int symbol_offset = 0;
        for (int length = 1; length <= MAXBITS; length++) {
            next_code = (next_code + this->codes_of_length[length - 1]) << 1;
            this->first_code[length] = next_code;
            this->first_symbol_index[length] = symbol_offset;
            symbol_offset += this->codes_of_length[length];
        }
        this->sorted_symbols.resize(symbol_offset);

        // place symbols in (length, then symbol value) order
        int fill_index[MAXBITS + 1];
        for (int length = 1; length <= MAXBITS; length++) {
            fill_index[length] = this->first_symbol_index[length];
        }
        for (size_t symbol = 0; symbol < lengths.size(); symbol++) {
            int length = lengths[symbol];
            if (length != 0) this->sorted_symbols[fill_index[length]++] = symbol;
        }
    }

    // Decode one symbol. Returns the symbol, or -1 if no valid code was found.
    int decode(BitReader& reader) const {
        int code = 0;
        int symbol_index = 0;
        for (int length = 1; length <= MAXBITS; length++) {
            code = (code << 1) | reader.readBit();
            int delta = code - this->first_code[length];
            if (delta >= 0 && delta < this->codes_of_length[length]) {
                return this->sorted_symbols[symbol_index + delta];
            }
            symbol_index += this->codes_of_length[length];
        }
        return -1;
    }

private:
    // codes_of_length[n]   = how many codes have length n
    // first_code[n]        = smallest canonical code value of length n
    // first_symbol_index[n]= position in sorted_symbols of the first length-n symbol
    int codes_of_length[MAXBITS + 1] = {};
    int first_code[MAXBITS + 1] = {};
    int first_symbol_index[MAXBITS + 1] = {};
    std::vector<int> sorted_symbols;
};

// DEFLATE decoder. Supports all three block types:
//   stored (BTYPE=00, RFC 3.2.4), fixed Huffman (BTYPE=01, RFC 3.2.6),
//   and dynamic Huffman (BTYPE=10, RFC 3.2.7).
class DeflateDecoder {
public:
    explicit DeflateDecoder(BitReader& reader) : reader(reader) {}

    // Decode a complete DEFLATE stream, returning the decompressed bytes.
    std::vector<uint8_t> decode() {
        this->output.clear();
        bool final_block;
        do {
            final_block = this->reader.readBit();
            int block_type = this->reader.readBits(2);
            switch (block_type) {
                case 0: decode_stored(); break;
                case 1: decode_fixed(); break;
                case 2: decode_dynamic(); break;
                default: throw std::runtime_error("reserved block type 3");
            }
        } while (!final_block);
        return this->output;
    }

private:
    BitReader& reader;
    std::vector<uint8_t> output;

    // Read a stored (uncompressed) block (RFC 1951 3.2.4).
    void decode_stored() {
        this->reader.alignToByte();
        int length = this->reader.readBits(16);
        int length_complement = this->reader.readBits(16);
        if ((length ^ length_complement) != 0xFFFF) {
            throw std::runtime_error("stored block length/complement mismatch");
        }
        for (int i = 0; i < length; i++) {
            this->output.push_back(this->reader.readBits(8));
        }
    }

    // Read a fixed-Huffman block (RFC 1951 3.2.6).
    void decode_fixed() {
        // literal/length code lengths: 0-143 -> 8, 144-255 -> 9,
        // 256-279 -> 7, 280-287 -> 8 (all 288 symbols participate, even though
        // 286-287 never appear)
        std::vector<uint8_t> litlen_lengths(288);
        for (int symbol = 0;   symbol <= 143; symbol++) litlen_lengths[symbol] = 8;
        for (int symbol = 144; symbol <= 255; symbol++) litlen_lengths[symbol] = 9;
        for (int symbol = 256; symbol <= 279; symbol++) litlen_lengths[symbol] = 7;
        for (int symbol = 280; symbol <= 287; symbol++) litlen_lengths[symbol] = 8;

        // distance codes 0-29 all get 5-bit codes
        std::vector<uint8_t> dist_lengths(30, 5);

        HuffmanDecoder litlen_decoder(litlen_lengths);
        HuffmanDecoder dist_decoder(dist_lengths);
        decode_huffman_block(litlen_decoder, dist_decoder, /*has_distance_codes=*/true);
    }

    // Read a dynamic-Huffman block (RFC 1951 3.2.7).
    void decode_dynamic() {
        int num_litlen_codes = this->reader.readBits(5) + 257;   // literal/length code count
        int num_dist_codes   = this->reader.readBits(5) + 1;     // distance code count
        int num_code_length_codes = this->reader.readBits(4) + 4;

        // the bit-lengths of the code-length Huffman code are stored in this
        // permuted order (RFC 1951 3.2.7)
        static constexpr int CODE_LENGTH_ORDER[19] = {
            16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
        };
        std::vector<uint8_t> code_length_lengths(19, 0);
        for (int i = 0; i < num_code_length_codes; i++) {
            code_length_lengths[CODE_LENGTH_ORDER[i]] = this->reader.readBits(3);
        }
        HuffmanDecoder code_length_decoder(code_length_lengths);

        // decode the combined literal/length + distance code-length sequence
        size_t total_lengths = num_litlen_codes + num_dist_codes;
        std::vector<uint8_t> code_lengths;
        code_lengths.reserve(total_lengths);
        while (code_lengths.size() < total_lengths) {
            int symbol = code_length_decoder.decode(this->reader);
            if (symbol < 0) throw std::runtime_error("invalid code-length code");
            if (symbol < 16) {
                code_lengths.push_back(symbol);
            } else if (symbol == 16) {            // copy previous length 3-6 times
                int repeat = this->reader.readBits(2) + 3;
                if (code_lengths.empty()) throw std::runtime_error("code 16 with no previous length");
                uint8_t previous = code_lengths.back();
                for (int i = 0; i < repeat; i++) code_lengths.push_back(previous);
            } else if (symbol == 17) {            // run of zeros, length 3-10
                int repeat = this->reader.readBits(3) + 3;
                for (int i = 0; i < repeat; i++) code_lengths.push_back(0);
            } else if (symbol == 18) {            // run of zeros, length 11-138
                int repeat = this->reader.readBits(7) + 11;
                for (int i = 0; i < repeat; i++) code_lengths.push_back(0);
            } else {
                throw std::runtime_error("invalid code-length symbol");
            }
        }
        if (code_lengths.size() != total_lengths) {
            throw std::runtime_error("code-length run overflowed the table");
        }

        std::vector<uint8_t> litlen_lengths(code_lengths.begin(), code_lengths.begin() + num_litlen_codes);
        std::vector<uint8_t> dist_lengths(code_lengths.begin() + num_litlen_codes, code_lengths.end());

        HuffmanDecoder litlen_decoder(litlen_lengths);
        bool has_distance_codes = false;
        for (uint8_t length : dist_lengths) if (length) { has_distance_codes = true; break; }
        HuffmanDecoder dist_decoder(dist_lengths);

        decode_huffman_block(litlen_decoder, dist_decoder, has_distance_codes);
    }

    void decode_huffman_block(const HuffmanDecoder& litlen_decoder,
                              const HuffmanDecoder& dist_decoder,
                              bool has_distance_codes) {
        for (;;) {
            int symbol = litlen_decoder.decode(this->reader);
            if (symbol < 0) throw std::runtime_error("invalid literal/length code");
            if (symbol < 256) {
                this->output.push_back(symbol);
            } else if (symbol == 256) {
                break;  // end of block
            } else if (symbol <= 285) {
                uint32_t length = decode_length(symbol);
                if (!has_distance_codes) throw std::runtime_error("length code but no distance tree");
                int dist_symbol = dist_decoder.decode(this->reader);
                if (dist_symbol < 0 || dist_symbol > 29) throw std::runtime_error("invalid distance code");
                uint32_t distance = decode_distance(dist_symbol);
                if (distance > this->output.size()) throw std::runtime_error("distance points before start");
                size_t source = this->output.size() - distance;
                for (uint32_t i = 0; i < length; i++) this->output.push_back(this->output[source + i]);
            } else {
                throw std::runtime_error("literal/length symbol out of range");
            }
        }
    }

    uint32_t decode_length(int symbol) {
        int length_index = symbol - 257;
        uint32_t length = LENGTH_INFO[length_index].base;
        int extra_bits = LENGTH_INFO[length_index].extra_bits;
        if (extra_bits > 0) length += this->reader.readBits(extra_bits);
        return length;
    }

    uint32_t decode_distance(int symbol) {
        uint32_t distance = DIST_INFO[symbol].base;
        int extra_bits = DIST_INFO[symbol].extra_bits;
        if (extra_bits > 0) distance += this->reader.readBits(extra_bits);
        return distance;
    }
};
