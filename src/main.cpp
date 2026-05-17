#include <fstream>
#include <iostream>
#include "bitops/bitwriter.hpp"

int main() {
    std::ofstream out("output.bin", std::ios::binary);

    BitWriter writer(out);
    writer.writeBits(0b1010, 4);
    writer.flush();
    return 0;
}
