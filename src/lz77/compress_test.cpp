#include "compress.hpp"
#include "../huffman/encode.hpp"
#include "shared.hpp"
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <zlib.h>
#include <gtest/gtest.h>

// helper: push all bytes through the streaming compressor and collect output.
static std::vector<LZ77Symbol> compressAll(const std::vector<uint8_t>& input) {
    std::vector<LZ77Symbol> out;
    LZ77Compressor compressor([&](LZ77Symbol s) { out.push_back(s); });
    for (uint8_t b : input) {
        compressor.push(b);
    }
    compressor.finish();
    return out;
}

// 4 literals, then 1 match, then 1 literal
TEST(LZ77_Compress, MatchInMiddle) {
    std::vector<uint8_t> input = {
        0x00, 0x01, 0x02, 0x03,
        0x00, 0x01, 0x02,
        0x04
    };

    auto out = compressAll(input);

    EXPECT_EQ(out.size(), 6u);

    EXPECT_EQ(out[0], (LZ77Symbol{false, 0x0, 0, 0}));
    EXPECT_EQ(out[1], (LZ77Symbol{false, 0x1, 0, 0}));
    EXPECT_EQ(out[2], (LZ77Symbol{false, 0x2, 0, 0}));
    EXPECT_EQ(out[3], (LZ77Symbol{false, 0x3, 0, 0}));

    EXPECT_EQ(out[4], (LZ77Symbol{true, 0x0, 4, 3}));

    EXPECT_EQ(out[5], (LZ77Symbol{false, 0x4, 0, 0}));
}

// 5 literals and then 1 match
TEST(LZ77_Compress, MatchAtEnd) {
    std::vector<uint8_t> input = {1, 2, 3, 4, 5, 1, 2, 3};
    auto out = compressAll(input);

    // 5 literals then a length-3 distance-5 match
    EXPECT_EQ(out.size(), 6u);
    EXPECT_EQ(out[0], (LZ77Symbol{false, 1, 0, 0}));
    EXPECT_EQ(out[1], (LZ77Symbol{false, 2, 0, 0}));
    EXPECT_EQ(out[2], (LZ77Symbol{false, 3, 0, 0}));
    EXPECT_EQ(out[3], (LZ77Symbol{false, 4, 0, 0}));
    EXPECT_EQ(out[4], (LZ77Symbol{false, 5, 0, 0}));
    EXPECT_EQ(out[5], (LZ77Symbol{true, 0, 5, 3}));
}

// empty input - should produce no output
TEST(LZ77_Compress, EmptyInput) {
    std::vector<uint8_t> input;
    auto out = compressAll(input);
    EXPECT_EQ(out.size(), 0u);
}

// all same bytes - should emit one literal then a single long match
TEST(LZ77_Compress, RunLength) {
    std::vector<uint8_t> input(100, 0xAA);
    auto out = compressAll(input);

    // First byte is a literal
    EXPECT_EQ(out[0], (LZ77Symbol{false, 0xAA, 0, 0}));
    // Second: match of length 99, distance 1 (overlap run-length)
    EXPECT_EQ(out[1], (LZ77Symbol{true, 0, 1, 99}));
    EXPECT_EQ(out.size(), 2u);
}

// all different - no matches, all literals
TEST(LZ77_Compress, NoMatches) {
    std::vector<uint8_t> input;
    for (uint8_t i = 0; i < 200; i++) {
        input.push_back(i);
    }
    auto out = compressAll(input);

    EXPECT_EQ(out.size(), 200u);
    for (uint8_t i = 0; i < 200; i++) {
        EXPECT_EQ(out[i], (LZ77Symbol{false, i, 0, 0}));
    }
}

// overlapping match - distance < length (run-length encoding)
// ie the match appears twice
TEST(LZ77_Compress, OverlappingMatch) {
    // "ABCABCABC" — first ABC are literals, then match length 6 distance 3
    std::vector<uint8_t> input = {'A', 'B', 'C', 'A', 'B', 'C', 'A', 'B', 'C'};
    auto out = compressAll(input);

    EXPECT_EQ(out.size(), 4u);
    EXPECT_EQ(out[0], (LZ77Symbol{false, 'A', 0, 0}));
    EXPECT_EQ(out[1], (LZ77Symbol{false, 'B', 0, 0}));
    EXPECT_EQ(out[2], (LZ77Symbol{false, 'C', 0, 0}));
    EXPECT_EQ(out[3], (LZ77Symbol{true, 0, 3, 6}));
}

// input larger than 32KB window - verify window slides correctly
TEST(LZ77_Compress, WindowSlide) {
    // input is 40000 bytes where each byte equals its index mod 256
    std::vector<uint8_t> input;
    for (size_t i = 0; i < 40000; i++) {
        input.push_back(i % 256);
    }

    auto out = compressAll(input);

    EXPECT_GT(out.size(), 0u);

    // every match must have distance <= 32768 (the window size)
    for (auto& sym : out) {
        if (sym.is_match) {
            EXPECT_LE(sym.distance, 32768u);
        }
    }
}

// regression: round-tripping an input bigger than the 32 KB window used to
// corrupt around byte 32540-32768 because absolute-position -> ring-index
// translation was wrong once the window wrapped. Push the symbols through a
// real DEFLATE encode and inflate with the system zlib to check the bytes.
TEST(LZ77_Compress, BigInputRoundTripsThroughDeflate) {
    // 60000 bytes: comfortably past the 32 KB window *and* past the point where
    // the lookahead (258) straddles the wrap.
    std::vector<uint8_t> input;
    for (size_t i = 0; i < 60000; i++) input.push_back(static_cast<uint8_t>(i % 256));

    std::vector<LZ77Symbol> symbols;
    LZ77Compressor comp([&](LZ77Symbol s) { symbols.push_back(s); });
    for (uint8_t b : input) comp.push(b);
    comp.finish();

    std::ostringstream out;
    BitWriter writer(out);
    BlockHuffmanEncoder enc(writer);
    for (LZ77Symbol s : symbols) enc.handle_symbol(s);
    enc.flush_dynamic(true);
    writer.flush();
    const std::string s = out.str();
    std::vector<uint8_t> deflated(s.begin(), s.end());

    // inflate with the system zlib (raw DEFLATE, wbits = -15)
    z_stream strm = {};
    ASSERT_EQ(inflateInit2(&strm, -15), Z_OK);
    strm.next_in = const_cast<Bytef*>(deflated.data());
    strm.avail_in = static_cast<uInt>(deflated.size());
    std::vector<uint8_t> recovered;
    unsigned char buf[4096];
    int ret;
    do {
        strm.next_out = buf;
        strm.avail_out = sizeof(buf);
        ret = inflate(&strm, Z_NO_FLUSH);
        recovered.insert(recovered.end(), buf, buf + (sizeof(buf) - strm.avail_out));
    } while (ret == Z_OK);
    inflateEnd(&strm);
    ASSERT_EQ(ret, Z_STREAM_END) << "inflate error: " << (strm.msg ? strm.msg : "?");

    EXPECT_EQ(recovered, input);
}
