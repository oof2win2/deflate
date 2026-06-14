// End-to-end test: LZ77 -> fixed-Huffman encoding must produce a raw DEFLATE
// stream that a real decoder (the system zlib) can inflate back to the input.
#include "encode.hpp"

#include "../lz77/compress.hpp"

#include <cstddef>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <zlib.h>
#include <gtest/gtest.h>

// run the full compression pipeline on `input`, producing a raw DEFLATE
// stream (no zlib/gzip header) in a single final block using fixed Huffman
static std::vector<uint8_t> encode_fixed(const std::vector<uint8_t>& input) {
    std::vector<LZ77Symbol> symbols;
    LZ77Compressor comp([&](LZ77Symbol s) { symbols.push_back(s); });
    for (uint8_t b : input) comp.push(b);
    comp.finish();

    std::ostringstream out;
    BitWriter writer(out);
    BlockHuffmanEncoder enc(writer);
    for (LZ77Symbol s : symbols) enc.handle_symbol(s);
    enc.flush(true);  // single final block
    writer.flush();

    const std::string s = out.str();
    return std::vector<uint8_t>(s.begin(), s.end());
}

// decompress a raw DEFLATE stream using the system zlib (wbits = -15)
static std::vector<uint8_t> inflate_raw(const std::vector<uint8_t>& data) {
    z_stream strm = {};
    if (inflateInit2(&strm, -15) != Z_OK) {
        throw std::runtime_error("inflateInit2 failed");
    }
    strm.next_in = const_cast<Bytef*>(data.data());
    strm.avail_in = static_cast<uInt>(data.size());

    std::vector<uint8_t> out;
    unsigned char buf[4096];
    int ret;
    do {
        strm.next_out = buf;
        strm.avail_out = sizeof(buf);
        ret = inflate(&strm, Z_NO_FLUSH);
        out.insert(out.end(), buf, buf + (sizeof(buf) - strm.avail_out));
    } while (ret == Z_OK);
    inflateEnd(&strm);

    if (ret != Z_STREAM_END) {
        throw std::runtime_error(std::string("inflate error: ") + strm.msg);
    }
    return out;
}

// round-trip helper: encode then inflate, returning whether it matches
static void expectRoundTrip(const std::vector<uint8_t>& input) {
    auto deflated = encode_fixed(input);
    auto recovered = inflate_raw(deflated);
    EXPECT_EQ(recovered, input) << "round-trip mismatch on input of " << input.size() << " bytes";
}

static std::vector<uint8_t> bytes(const std::string& s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

TEST(FixedHuffmanEncode, Empty) {
    expectRoundTrip({});
}

TEST(FixedHuffmanEncode, SingleByte) {
    expectRoundTrip(bytes("x"));
}

TEST(FixedHuffmanEncode, LiteralsOnlyNoMatches) {
    expectRoundTrip(bytes("abcdef"));
}

TEST(FixedHuffmanEncode, SmallMatch) {
    expectRoundTrip(bytes("abcabcabc"));
}

TEST(FixedHuffmanEncode, AllByteValuesTwice) {
    // bytes 0..255 then 0..255 again: exercises both the 8-bit (0-143) and
    // 9-bit (144-255) literal code ranges, plus matches.
    std::vector<uint8_t> input;
    for (int pass = 0; pass < 2; pass++)
        for (int v = 0; v < 256; v++) input.push_back(static_cast<uint8_t>(v));
    expectRoundTrip(input);
}

TEST(FixedHuffmanEncode, LongRun) {
    // 1000 identical bytes: long distance-1 matches, exercising length codes
    // that carry extra bits.
    std::vector<uint8_t> input(1000, 'A');
    expectRoundTrip(input);
}

TEST(FixedHuffmanEncode, RepeatedSentence) {
    std::string s = "the quick brown fox jumps over the lazy dog. ";
    std::string input;
    for (int i = 0; i < 30; i++) input += s;
    expectRoundTrip(bytes(input));
}
