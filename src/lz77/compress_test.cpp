#include "compress.hpp"
#include "shared.hpp"
#include <cstdint>
#include <gtest/gtest.h>

// Demonstrate some basic assertions.
TEST(LZ77_Compress, BasicProcessing) {
    std::vector<uint8_t> input = std::vector<uint8_t>();
    input.push_back(0x00);
    input.push_back(0x01);
    input.push_back(0x02);
    input.push_back(0x03);

    input.push_back(0x00);
    input.push_back(0x01);
    input.push_back(0x02);

    input.push_back(0x04);

    LZ77Compressor compressor(input);

    compressor.processAll();

    auto out = compressor.getOutput();

    EXPECT_EQ(out.size(), 6);

    EXPECT_EQ(out[0], (LZ77Symbol {false, 0x0, 0, 0}));
    EXPECT_EQ(out[1], (LZ77Symbol {false, 0x1, 0, 0}));
    EXPECT_EQ(out[2], (LZ77Symbol {false, 0x2, 0, 0}));
    EXPECT_EQ(out[3], (LZ77Symbol {false, 0x3, 0, 0}));

    EXPECT_EQ(out[4], (LZ77Symbol {true, 0x0, 3, 4}));

    EXPECT_EQ(out[5], (LZ77Symbol {false, 0x4, 0, 0}));
}
