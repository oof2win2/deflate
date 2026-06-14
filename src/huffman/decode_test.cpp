// Decode tests: compress with the system zlib (which produces dynamic Huffman
// blocks for large-enough inputs) and verify our DeflateDecoder recovers them.
#include "decode.hpp"

#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <zlib.h>
#include <gtest/gtest.h>

// Compress to a raw DEFLATE stream (no zlib/gzip header) using zlib at level 6,
// which yields dynamic Huffman blocks for sufficiently large inputs.
static std::vector<uint8_t> zlib_deflate_raw(const std::vector<uint8_t>& input) {
    z_stream strm = {};
    if (deflateInit2(&strm, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw std::runtime_error("deflateInit2 failed");
    }
    strm.next_in = const_cast<Bytef*>(input.data());
    strm.avail_in = static_cast<uInt>(input.size());

    std::vector<uint8_t> out;
    unsigned char buf[4096];
    int ret;
    do {
        strm.next_out = buf;
        strm.avail_out = sizeof(buf);
        ret = deflate(&strm, Z_FINISH);
        out.insert(out.end(), buf, buf + (sizeof(buf) - strm.avail_out));
    } while (ret != Z_STREAM_END);
    deflateEnd(&strm);
    return out;
}

static std::vector<uint8_t> our_decode(const std::vector<uint8_t>& deflated) {
    std::string s(deflated.begin(), deflated.end());
    std::istringstream in(s);
    BitReader reader(in);
    return DeflateDecoder(reader).decode();
}

static std::vector<uint8_t> bytes(const std::string& s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

static void expectRoundTrip(const std::vector<uint8_t>& input) {
    auto deflated = zlib_deflate_raw(input);
    auto recovered = our_decode(deflated);
    ASSERT_EQ(deflated.empty(), input.empty() && recovered.empty())
        << "unexpected empty/non-empty mismatch";
    EXPECT_EQ(recovered, input) << "decode mismatch on " << input.size() << " bytes";
}

TEST(DeflateDecode, DynamicRepetitiveText) {
    // ~2.4KB; large enough that zlib picks dynamic Huffman (BTYPE=10) at level 6.
    std::string s;
    for (int i = 0; i < 55; i++) s += "the quick brown fox jumps over the lazy dog. ";
    expectRoundTrip(bytes(s));
}

TEST(DeflateDecode, DynamicProse) {
    std::string base = "Call me Ishmael. Some years ago, never mind how long precisely, "
                       "having little or no money in my purse, and nothing particular to "
                       "interest me on shore, I thought I would sail about a little. ";
    std::string s;
    for (int i = 0; i < 30; i++) s += base;
    expectRoundTrip(bytes(s));
}

TEST(DeflateDecode, DynamicVaryingFrequencies) {
    // changing line numbers shift symbol frequencies across the block
    std::string s;
    for (int i = 0; i < 80; i++) {
        s += "line " + std::to_string(i) + ": pack my box with five dozen liquor jugs. ";
    }
    expectRoundTrip(bytes(s));
}
