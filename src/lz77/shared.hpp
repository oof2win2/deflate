
#pragma once

#include <cstdint>

struct LZ77Symbol {
    /**
     * true if it's a match for lz77, false if literal
     */
    bool is_match;

    /**
     * the literal, nullable
     */
    uint8_t literal;

    /**
     * match distance
     */
    uint16_t distance;
    /**
     * match length
     */
    uint16_t length;
};
