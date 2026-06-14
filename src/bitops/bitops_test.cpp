#include "bitreader.hpp"
#include "bitwriter.hpp"
#include <fstream>
#include <gtest/gtest.h>

// Demonstrate some basic assertions.
TEST(Bitops, BasicRW) {
  std::ofstream out("bitops-basicrw", std::ios::binary);
  BitWriter writer(out);

  writer.writeBits(0x4a, 8);
  writer.writeBits(0x34, 8);
  writer.flush();
  out.close(); // close the bitstream

  std::ifstream in("bitops-basicrw", std::ios::binary);
  BitReader reader(in);
  int readFirst = reader.readBits(8);
  int readSecond = reader.readBits(8);
  EXPECT_EQ(readFirst, 0x4a);
  EXPECT_EQ(readSecond, 0x34);
}
