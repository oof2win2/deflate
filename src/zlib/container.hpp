#pragma once

// RFC 1950 zlib container around the raw RFC 1951 DEFLATE codec:
//   [ 2-byte header (CMF/FLG) ][ raw DEFLATE stream ][ 4-byte Adler-32 (BE) ]
//
// compress() runs LZ77 -> auto-selecting Huffman encoder (fixed/dynamic/stored);
// decompress() inflates with our DeflateDecoder and verifies the Adler-32.

#include "../bitops/bitreader.hpp"
#include "../bitops/bitwriter.hpp"
#include "../huffman/decode.hpp"
#include "../huffman/encode.hpp"
#include "../lz77/compress.hpp"

#include <cstddef>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace zlib {

// Adler-32 over `len` bytes (RFC 1950). s1 starts at 1, s2 at 0; each byte
// updates s1 = (s1 + byte) mod 65521, s2 = (s2 + s1) mod 65521; the checksum
// is (s2 << 16) | s1.
inline uint32_t adler32(const uint8_t* data, size_t len) {
    constexpr uint32_t MOD = 65521;
    uint32_t s1 = 1, s2 = 0;
    for (size_t i = 0; i < len; i++) {
        s1 = (s1 + data[i]) % MOD;
        s2 = (s2 + s1) % MOD;
    }
    return (s2 << 16) | s1;
}

// Compress `len` bytes into a zlib-wrapped stream.
inline std::vector<uint8_t> compress(const uint8_t* data, size_t len) {
    // LZ77 stage
    std::vector<LZ77Symbol> symbols;
    LZ77Compressor lz([&](LZ77Symbol s) { symbols.push_back(s); });
    for (size_t i = 0; i < len; i++) lz.push(data[i]);
    lz.finish();

    // Huffman stage: one final block, auto-selecting the cheapest block type.
    std::ostringstream out;
    BitWriter writer(out);
    BlockHuffmanEncoder enc(writer);
    for (LZ77Symbol s : symbols) enc.handle_symbol(s);
    enc.flush_best(true, data, len);
    writer.flush();

    const std::string deflate = out.str();

    // assemble the zlib container
    std::vector<uint8_t> result;
    result.reserve(2 + deflate.size() + 4);
    result.push_back(0x78);  // CMF: CM=8 (deflate), CINFO=7 (32 KB window)
    result.push_back(0x9c);  // FLG: FLEVEL=2, FDICT=0, FCHECK so (CMF<<8|FLG)%31==0
    result.insert(result.end(), deflate.begin(), deflate.end());
    uint32_t cksum = adler32(data, len);
    result.push_back(static_cast<uint8_t>((cksum >> 24) & 0xFF));
    result.push_back(static_cast<uint8_t>((cksum >> 16) & 0xFF));
    result.push_back(static_cast<uint8_t>((cksum >> 8) & 0xFF));
    result.push_back(static_cast<uint8_t>(cksum & 0xFF));
    return result;
}

// Decompress a zlib-wrapped stream. Throws std::runtime_error on a malformed
// header, an unsupported feature (preset dictionary / oversized window), a
// decode error, or an Adler-32 mismatch.
inline std::vector<uint8_t> decompress(const uint8_t* data, size_t len) {
    if (len < 6) throw std::runtime_error("zlib stream too short");

    uint8_t cmf = data[0];
    uint8_t flg = data[1];
    if ((cmf & 0x0F) != 8) throw std::runtime_error("zlib: not deflate (CM != 8)");
    if (((static_cast<uint16_t>(cmf) << 8) | flg) % 31 != 0)
        throw std::runtime_error("zlib: bad header check bits");
    if (flg & 0x20) throw std::runtime_error("zlib: preset dictionary not supported");
    if ((cmf >> 4) > 7) throw std::runtime_error("zlib: window size too large (> 32 KB)");

    // The DEFLATE stream sits between the 2-byte header and the 4-byte trailer;
    // feed the decoder everything after the header — it stops at the final EOB
    // and naturally ignores the trailing checksum bytes.
    std::string stream(reinterpret_cast<const char*>(data + 2), len - 2);
    std::istringstream in(stream);
    BitReader reader(in);
    std::vector<uint8_t> out = DeflateDecoder(reader).decode();

    // Adler-32 trailer is the last 4 bytes (big-endian).
    uint32_t stored = (uint32_t(data[len - 4]) << 24) | (uint32_t(data[len - 3]) << 16) |
                      (uint32_t(data[len - 2]) << 8) | uint32_t(data[len - 1]);
    uint32_t actual = adler32(out.data(), out.size());
    if (stored != actual) throw std::runtime_error("zlib: Adler-32 checksum mismatch");

    return out;
}

} // namespace zlib
