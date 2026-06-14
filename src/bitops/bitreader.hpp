#pragma once

#include <cstdint>
#include <istream>

struct BitReader {
private:
    uint8_t buffer = 0;
    int bit_count = 0;
    std::istream& in;

public:
    BitReader(std::istream& in) : in(in) {}

    bool readBit() {
        if (bit_count == 0) {
            int byte = in.get();
            if (byte == EOF) {
                return false;
            }
            buffer = static_cast<uint8_t>(byte);
            bit_count = 8;
        }

        bool bit = buffer & 1;
        buffer >>= 1;
        bit_count--;
        return bit;
    }

    uint32_t readBits(int count) {
        uint32_t value = 0;
        for (int i = 0; i < count; i++) {
            if (readBit()) {
                value |= (1u << i);
            }
        }
        return value;
    }

    // discard the remaining bits in the current partial byte so the next read
    // starts at a byte boundary. required before the LEN/NLEN fields of a
    // stored block - rfc1951 3.2.4
    void alignToByte() {
        bit_count = 0;
    }
};
