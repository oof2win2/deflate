// End-to-end decode test: a real encoder (the system zlib) must produce a raw
// DEFLATE stream that our DeflateDecoder can turn back into the input. Mirrors
// encode_test.cpp but with the roles swapped (zlib compresses, we decompress).
#include "decode.hpp"

#include <cstdint>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <zlib.h>
#include <gtest/gtest.h>

// compress `input` to a raw DEFLATE stream (no zlib/gzip header) using zlib
static std::vector<uint8_t> zlib_deflate_raw(const std::vector<uint8_t>& input, int level = 6) {
    z_stream strm = {};
    if (deflateInit2(&strm, level, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw std::runtime_error("deflateInit2 failed");
    }
    strm.next_in = const_cast<Bytef*>(input.data());
    strm.avail_in = input.size();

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

// decompress a raw DEFLATE stream using our DeflateDecoder
static std::vector<uint8_t> our_decode(const std::vector<uint8_t>& deflated) {
    std::string s(deflated.begin(), deflated.end());
    std::istringstream in(s);
    BitReader reader(in);
    return DeflateDecoder(reader).decode();
}

// round-trip helper: compress with zlib, decompress with us, compare
static void expectRoundTrip(const std::vector<uint8_t>& input, int level = 6) {
    auto deflated = zlib_deflate_raw(input, level);
    auto recovered = our_decode(deflated);
    EXPECT_EQ(recovered, input) << "decode mismatch on input of " << input.size() << " bytes";
}

static std::vector<uint8_t> bytes(const std::string& s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

TEST(DeflateDecode, Empty) {
    expectRoundTrip({});
}

TEST(DeflateDecode, SingleByte) {
    expectRoundTrip(bytes("x"));
}

TEST(DeflateDecode, LiteralsOnlyNoMatches) {
    expectRoundTrip(bytes("abcdef"));
}

TEST(DeflateDecode, SmallMatch) {
    expectRoundTrip(bytes("abcabcabc"));
}

TEST(DeflateDecode, AllByteValuesTwice) {
    // bytes 0..255 then 0..255 again: exercises both the 8-bit (0-143) and
    // 9-bit (144-255) fixed literal code ranges, plus matches.
    std::vector<uint8_t> input;
    for (int pass = 0; pass < 2; pass++)
        for (int v = 0; v < 256; v++) input.push_back(v);
    expectRoundTrip(input);
}

TEST(DeflateDecode, LongRun) {
    // 1000 identical bytes: long distance-1 matches, exercising length codes
    // that carry extra bits.
    std::vector<uint8_t> input(1000, 'A');
    expectRoundTrip(input);
}

TEST(DeflateDecode, RepeatedSentence) {
    std::string s = "the quick brown fox jumps over the lazy dog. ";
    std::string input;
    for (int i = 0; i < 30; i++) input += s;
    expectRoundTrip(bytes(input));
}

// --- block-type coverage ---

TEST(DeflateDecode, StoredBlock) {
    // incompressible random data forces zlib into a stored block (BTYPE=00)
    std::mt19937 rng(1234);
    std::uniform_int_distribution<int> dist(0, 255);
    std::vector<uint8_t> input(1000);
    for (auto& b : input) b = dist(rng);
    expectRoundTrip(input);
}

TEST(DeflateDecode, DynamicBlock) {
    // ~2.4KB of repeated text is large enough that zlib at level 6 chooses a
    // dynamic-Huffman block (BTYPE=10).
    std::string s = "the quick brown fox jumps over the lazy dog. ";
    std::string input;
    for (int i = 0; i < 55; i++) input += s;
    expectRoundTrip(bytes(input));
}

TEST(DeflateDecode, MultipleLevels) {
    // exercise zlib's level-dependent encodings on a moderately varied input
    std::string input;
    for (int i = 0; i < 80; i++) {
        input += "line " + std::to_string(i) + ": pack my box with five dozen liquor jugs. ";
    }
    for (int level : {1, 6, 9}) {
        SCOPED_TRACE("level " + std::to_string(level));
        expectRoundTrip(bytes(input), level);
    }
}
