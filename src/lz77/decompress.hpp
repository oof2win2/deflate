
#pragma once

#include "../utils/circular_arr.hpp"
#include "shared.hpp"
#include "consts.hpp"
#include <cstdint>
#include <functional>

/**
 * symbols are pushed one at a time via push()
 */
class LZ77Decompressor {
public:
    using Callback = std::function<void(uint8_t)>;

    LZ77Decompressor(Callback cb) {
        this->onByte = cb;
    }

    /**
     * push a single byte into the compressor.
     * when enough lookahead has accumulated, compressor will emit
     * LZ77Symbols through callback
     */
    void push(LZ77Symbol symbol) {
        if (!symbol.is_match) {
            onByte(symbol.literal);
            window.push(symbol.literal);
            return;
        }

        size_t start = window.len() - symbol.distance;
        for (int i = 0; i < symbol.length; i++) {
            uint8_t b = window[start + i];
            onByte(b);
            window.push(b); // it becomes part of the window again
        }
    }

private:
    // output callback
    Callback onByte;

    // sliding window
    CircularArray<uint8_t> window{LZ77_WINDOW_SIZE};
};
