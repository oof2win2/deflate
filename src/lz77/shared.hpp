
#pragma once

#include <cstddef>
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
    //
    // overload eq for easy tests
    bool operator==(const LZ77Symbol& other) const {
        if (is_match != other.is_match) return false;
        if (literal != other.literal) return false;
        if (distance != other.distance) return false;
        if (length != other.length) return false;

        return true;
    }
};
