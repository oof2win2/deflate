// End-to-end test: LZ77 -> fixed-Huffman encoding must produce a raw DEFLATE
// stream that a real decoder (the system zlib) can inflate back to the input.
#include "encode.hpp"
#include "decode.hpp"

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

// like encode_fixed, but emits a dynamic-Huffman block (BTYPE=10)
static std::vector<uint8_t> encode_dynamic(const std::vector<uint8_t>& input) {
    std::vector<LZ77Symbol> symbols;
    LZ77Compressor comp([&](LZ77Symbol s) { symbols.push_back(s); });
    for (uint8_t b : input) comp.push(b);
    comp.finish();

    std::ostringstream out;
    BitWriter writer(out);
    BlockHuffmanEncoder enc(writer);
    for (LZ77Symbol s : symbols) enc.handle_symbol(s);
    enc.flush_dynamic(true);  // single final block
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
    strm.avail_in = data.size();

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

// round-trip a dynamic-Huffman stream through *both* the system zlib and our
// own DeflateDecoder. A mismatch means either the dynamic header, the code
// trees, or the length-limiting pass produced something a decoder rejects.
static void expectDynamicRoundTrip(const std::vector<uint8_t>& input) {
    auto deflated = encode_dynamic(input);

    auto zlib_recovered = inflate_raw(deflated);
    EXPECT_EQ(zlib_recovered, input)
        << "zlib rejected our dynamic stream (input size " << input.size() << ")";

    std::string s(deflated.begin(), deflated.end());
    std::istringstream in(s);
    BitReader reader(in);
    auto our_recovered = DeflateDecoder(reader).decode();
    EXPECT_EQ(our_recovered, input)
        << "our decoder rejected our dynamic stream (input size " << input.size() << ")";
}

static std::vector<uint8_t> bytes(const std::string& s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

TEST(DeflateEncode, Empty) {
    expectRoundTrip({});
}

TEST(DeflateEncode, SingleByte) {
    expectRoundTrip(bytes("x"));
}

TEST(DeflateEncode, LiteralsOnlyNoMatches) {
    expectRoundTrip(bytes("abcdef"));
}

TEST(DeflateEncode, SmallMatch) {
    expectRoundTrip(bytes("abcabcabc"));
}

TEST(DeflateEncode, AllByteValuesTwice) {
    // bytes 0..255 then 0..255 again: exercises both the 8-bit (0-143) and
    // 9-bit (144-255) literal code ranges, plus matches.
    std::vector<uint8_t> input;
    for (int pass = 0; pass < 2; pass++)
        for (int v = 0; v < 256; v++) input.push_back(v);
    expectRoundTrip(input);
}

TEST(DeflateEncode, LongRun) {
    // 1000 identical bytes: long distance-1 matches, exercising length codes
    // that carry extra bits.
    std::vector<uint8_t> input(1000, 'A');
    expectRoundTrip(input);
}

TEST(DeflateEncode, RepeatedSentence) {
    std::string s = "the quick brown fox jumps over the lazy dog. ";
    std::string input;
    for (int i = 0; i < 30; i++) input += s;
    expectRoundTrip(bytes(input));
}

// -- dynamic Huffman (BTYPE=10) ---
//
// Each dynamic case must round-trip through both zlib and our own decoder.

TEST(DeflateEncodeDynamic, Empty) {
    // zero distance codes used -> the encoder must synthesize a valid (complete)
    // distance tree anyway
    expectDynamicRoundTrip({});
}

TEST(DeflateEncodeDynamic, SingleByte) {
    expectDynamicRoundTrip(bytes("x"));
}

TEST(DeflateEncodeDynamic, LiteralsOnlyNoMatches) {
    expectDynamicRoundTrip(bytes("abcdef"));
}

TEST(DeflateEncodeDynamic, SmallMatch) {
    expectDynamicRoundTrip(bytes("abcabcabc"));
}

TEST(DeflateEncodeDynamic, AllByteValuesTwice) {
    // exercises the full literal range plus a wide spread of distance codes
    std::vector<uint8_t> input;
    for (int pass = 0; pass < 2; pass++)
        for (int v = 0; v < 256; v++) input.push_back(v);
    expectDynamicRoundTrip(input);
}

TEST(DeflateEncodeDynamic, LongRun) {
    expectDynamicRoundTrip(std::vector<uint8_t>(1000, 'A'));
}

TEST(DeflateEncodeDynamic, RepeatedSentence) {
    std::string s = "the quick brown fox jumps over the lazy dog. ";
    std::string input;
    for (int i = 0; i < 60; i++) input += s;
    expectDynamicRoundTrip(bytes(input));
}

TEST(DeflateEncodeDynamic, SkewedDistributionBeatsFixed) {
    // Highly skewed literal frequencies are exactly what custom (dynamic)
    // Huffman trees are for: a near-binary alphabet gets 1-bit codes instead of
    // fixed 7/8/9-bit codes, so the dynamic stream should be smaller.
    std::string in;
    for (int i = 0; i < 20000; i++) in += (i % 3 == 0) ? 'A' : 'B';
    for (int i = 0; i < 5; i++) in += char(200 + i);
    auto input = bytes(in);

    auto dyn = encode_dynamic(input);
    auto fix = encode_fixed(input);
    EXPECT_LT(dyn.size(), fix.size())
        << "dynamic (" << dyn.size() << ") should beat fixed (" << fix.size() << ")";
    // and it must still round-trip
    EXPECT_EQ(inflate_raw(dyn), input);
}

TEST(DeflateEncodeDynamic, SkewedFrequencies) {
    // a large input with a skewed symbol distribution: a near-binary alphabet
    // dominates, with a long tail of rare distinct bytes. This stresses the
    // dynamic trees across many literal/length and distance codes and still
    // must round-trip
    std::string in;
    for (int i = 0; i < 16000; i++) in += "AB";   // 32 KB of dominant bytes
    for (int v = 0; v < 200; v++) in += char(v);   // rare distinct tail
    expectDynamicRoundTrip(bytes(in));
}

TEST(DeflateEncodeDynamic, ManyDistinctLiterals) {
    // drive the dynamic encoder with hand-built LZ77 symbols whose literal
    // frequencies follow a Fibonacci distribution -- the Huffman worst case for
    // tree depth, so the literal/length tree gets close to (and may hit) the
    // 15-bit cap. Whatever the limiter decides, the dynamic stream must still
    // round-trip through both decoders. Symbols are fed straight to the encoder
    // (no LZ77) so the skewed distribution is preserved instead of collapsing
    // into matches.
    uint32_t fib[17];
    fib[0] = fib[1] = 1;
    for (int i = 2; i < 17; i++) fib[i] = fib[i - 1] + fib[i - 2];

    std::ostringstream out;
    BitWriter writer(out);
    BlockHuffmanEncoder enc(writer);
    // byte values 0..16 used as literals; each appears fib[value] times
    for (int v = 0; v < 17; v++)
        for (uint32_t k = 0; k < fib[v]; k++)
            enc.handle_symbol(LZ77Symbol{false, static_cast<uint8_t>(v), 0, 0});
    enc.flush_dynamic(true);
    writer.flush();

    const std::string s = out.str();
    std::vector<uint8_t> deflated(s.begin(), s.end());

    std::vector<uint8_t> input;
    for (int v = 0; v < 17; v++)
        for (uint32_t k = 0; k < fib[v]; k++)
            input.push_back(v);

    EXPECT_EQ(inflate_raw(deflated), input);
    std::istringstream in2(s);
    BitReader reader(in2);
    EXPECT_EQ(DeflateDecoder(reader).decode(), input);
}
