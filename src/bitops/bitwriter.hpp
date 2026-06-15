#pragma once

#include <cstdint>
#include <ostream>

struct BitWriter {
private:
    uint8_t buffer = 0;
    int bit_count = 0;
    std::ostream& out;

public:
    BitWriter(std::ostream& out) : out(out) {}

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

    // discard the remaining bits in the current partial byte so the next write
    // starts at a byte boundary. required before the LEN/NLEN fields of a stored
    // block (rfc1951 3.2.4). the padding bits are left as 0 and ignored by the
    // decoder.
    void alignToByte() {
        if (bit_count > 0) {
            out.put(buffer);
            buffer = 0;
            bit_count = 0;
        }
    }
};
