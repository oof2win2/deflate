#include "compress.hpp"
#include "decompress.hpp"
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

static std::vector<uint8_t> decompressAll(const std::vector<LZ77Symbol>& input) {
    std::vector<uint8_t> out;
    LZ77Decompressor decompressor([&](uint8_t s) {out.push_back(s);});
    for (LZ77Symbol s : input) {
        decompressor.push(s);
    }
    return out;
}

TEST(LZ77_Decompress, LiteralsOnly) {
    std::vector<uint8_t> input = {
        0x00, 0x01, 0x02, 0x03, 0x04
    };

    auto compressed = compressAll(input);
    auto decompressed = decompressAll(compressed);

    for (int i = 0; i < input.size(); i++) {
        EXPECT_EQ(decompressed[i], input[i]);
    }
}

TEST(LZ77_Decompress, RepeatTwice) {
    std::vector<uint8_t> input = {
        0x00, 0x01, 0x02, 0x03,
        0x00, 0x01, 0x02, 0x03,
    };

    auto compressed = compressAll(input);
    auto decompressed = decompressAll(compressed);

    for (int i = 0; i < input.size(); i++) {
        EXPECT_EQ(decompressed[i], input[i]);
    }
}


TEST(LZ77_Decompress, MixLiteralMatch) {
    std::vector<uint8_t> input = {
        0x00, 0x01, 0x02, 0x03,
        0x00, 0x01, 0x02, 0x04
    };

    auto compressed = compressAll(input);
    auto decompressed = decompressAll(compressed);

    for (int i = 0; i < input.size(); i++) {
        EXPECT_EQ(decompressed[i], input[i]);
    }
}
