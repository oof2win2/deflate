#include "compress.hpp"
#include "shared.hpp"
#include <cstdint>
#include <gtest/gtest.h>
#include <vector>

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

    EXPECT_EQ(out[4], (LZ77Symbol{true, 0x0, 3, 4}));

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
    EXPECT_EQ(out[5], (LZ77Symbol{true, 0, 3, 5}));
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
    EXPECT_EQ(out[1], (LZ77Symbol{true, 0, 99, 1}));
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
    for (int i = 0; i < 200; i++) {
        EXPECT_EQ(out[i], (LZ77Symbol{false, static_cast<uint8_t>(i), 0, 0}));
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
    EXPECT_EQ(out[3], (LZ77Symbol{true, 0, 6, 3}));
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
