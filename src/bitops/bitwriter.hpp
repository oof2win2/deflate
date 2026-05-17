#pragma once

#include <cstdint>
#include <fstream>

struct BitWriter {
private:
    uint8_t buffer = 0;
    int bit_count = 0;
    std::ofstream& out;

public:
    BitWriter(std::ofstream& out) : out(out) {}

    void writeBits(uint32_t value, int count) {
        for (int i = 0; i < count; i++) {
            bool bit = (value >> i) & 1;

            if (bit) {
                buffer |= (1 << bit_count);
            }

            bit_count++;

            if (bit_count == 8) {
                out.put(buffer);
                buffer = 0;
                bit_count = 0;
            }
        }
    }

    void flush() {
        if (bit_count > 0) {
            out.put(buffer);
        }
    }
};
