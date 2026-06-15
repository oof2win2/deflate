#pragma once

#include "../utils/circular_arr.hpp"
#include "../utils/fnv1a.hpp"
#include "shared.hpp"
#include "consts.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <vector>

struct Match {
    uint16_t length;   // How many bytes match
    uint16_t distance; // How far back the match is
};

/**
 * bytes are pushed one at a time via push()
 * compressor accumulates data in a fixed-size circular window and only attempts
 * to find matches once it has enough lookahead (>= MAX_MATCH_LEN)
 * symbols are emitted through a callback
 *
 * call finish() after the last byte to flush any remaining pending data
 */
class LZ77Compressor {
public:
    using Callback = std::function<void(LZ77Symbol)>;

    LZ77Compressor(Callback cb) {
        this->onSymbol = cb;
        std::fill(std::begin(head), std::end(head), -1);
        std::fill(std::begin(prev), std::end(prev), -1);
    }

    /**
     * push a single byte into the compressor.
     * when enough lookahead has accumulated, compressor will emit
     * LZ77Symbols through callback
     */
    void push(uint8_t byte) {
        window.push(byte);
        totalBytesPushed++;
        process();
    }

    /**
     * flush any remaining pending bytes that were waiting for
     * must be called after the last push()
     */
    void finish() {
        // process everything that's left
        while (totalBytesProcessed < totalBytesPushed) {
            step();
        }
    }

private:
    // output callback
    Callback onSymbol;

    // sliding window
    CircularArray<uint8_t> window{LZ77_WINDOW_SIZE};

    // absolute stream tracking
    size_t totalBytesPushed   = 0;
    size_t totalBytesProcessed = 0;

    // hash chains (absolute positions)
    // head[hash]        = most recent absolute stream position with that hash
    // prev[abs % WINDOW] = previous absolute position with the same hash
    std::array<int, HASH_SIZE> head;
    std::array<int, LZ77_WINDOW_SIZE> prev;

    /**
     * the absolute stream position of the oldest byte still held in the
     * window (i.e. window logical index 0). Before the window fills this is 0;
     * once it fills it advances one step per pushed byte.
     */
    size_t windowFloor() const {
        return totalBytesPushed > LZ77_WINDOW_SIZE
                   ? totalBytesPushed - LZ77_WINDOW_SIZE
                   : 0;
    }

    /**
     * read a byte at an absolute stream position (must still be live in the
     * window: windowFloor() <= absolutePos < totalBytesPushed). The ring is
     * filled strictly sequentially, so absolute position `p` lives at logical
     * index `p - windowFloor()`.
     */
    uint8_t readAtAbsolutePos(size_t absolutePos) const {
        return window[absolutePos - windowFloor()];
    }

    /**
     * called after each push() to try to emit symbols while there is
     * enough lookahead
     */
    void process() {
        while (totalBytesPushed - totalBytesProcessed >= LZ77_MAX_MATCH_LEN) {
            step();
        }
    }

    void step() {
        // cur is the absolute position of the current byte
        size_t cur = totalBytesProcessed;
        size_t remaining = totalBytesPushed - cur;

        if (remaining == 0) return;

        // if we have fewer than MIN_MATCH_LEN bytes left, emit as literal
        if (remaining < LZ77_MIN_MATCH_LEN) {
            emitLiteral(readAtAbsolutePos(cur));
            totalBytesProcessed++;
            return;
        }

        // compute hash at current position
        uint32_t posHash = hashPos(cur);

        // search for matches before updating the list
        Match bestMatch = findLongestMatch(cur, posHash);

        // update the hash chain with the current (absolute) position
        prev[cur % LZ77_WINDOW_SIZE] = head[posHash];
        head[posHash] = cur;

        if (bestMatch.length >= LZ77_MIN_MATCH_LEN) {
            emitMatch(bestMatch.length, bestMatch.distance);
            totalBytesProcessed += bestMatch.length;
        } else {
            emitLiteral(readAtAbsolutePos(cur));
            totalBytesProcessed++;
        }
    }

    /**
     * hash the MIN_MATCH_LEN bytes starting at absolute position `pos`.
     * reads from the circular window.
     */
    uint32_t hashPos(size_t pos) const {
        uint8_t buf[LZ77_MIN_MATCH_LEN];
        for (size_t i = 0; i < LZ77_MIN_MATCH_LEN; i++)
            buf[i] = readAtAbsolutePos(pos + i);
        return fnv1a(buf, LZ77_MIN_MATCH_LEN) & (HASH_SIZE - 1);
    }

    /**
     * walk the hash chain for `posHash` and return the longest match
     * at absolute position `curPos`
     */
    Match findLongestMatch(size_t curPos, uint32_t posHash) const {
        size_t remaining = totalBytesPushed - curPos;
        // we know there is >= MAX_MATCH_LEN lookahead.
        size_t maxLen = std::min(LZ77_MAX_MATCH_LEN, remaining);

        uint16_t best_len  = LZ77_MIN_MATCH_LEN - 1;
        uint16_t best_dist = 0;
        int steps = 0;

        int currentMatch = head[posHash];

        // while there is another match to be found, process
        while (currentMatch != -1) {
            // reject candidates that have fallen out of the window. Use the
            // true window floor (totalBytesPushed - WINDOW), not curPos - WINDOW:
            // totalBytesProcessed can lag totalBytesPushed by up to the
            // lookahead (~258), so curPos - WINDOW could index slots that were
            // already overwritten.
            if (static_cast<size_t>(currentMatch) < windowFloor()) break;
            if (steps > LZ77_MAX_MATCH_LEN) break;

            int len = measureMatch(curPos, currentMatch, maxLen);
            if (len > best_len) {
                best_len  = len;
                best_dist = curPos - currentMatch;
            }

            if (best_len == LZ77_MAX_MATCH_LEN) break;

            currentMatch = prev[currentMatch % LZ77_WINDOW_SIZE];
            steps++;
        }

        if (best_len >= LZ77_MIN_MATCH_LEN)
            return Match{ best_len, best_dist };
        return Match{ 0, 0 };
    }

    /**
     * compare bytes at `curPos` and `matchPos` (both absolute) up to
     * `maxLen` bytes.
     */
    int measureMatch(size_t curPos, size_t matchPos, size_t maxLen) const {
        int len = 0;
        while (len < maxLen) {
            if (readAtAbsolutePos(curPos + len) != readAtAbsolutePos(matchPos + len)) break;
            len++;
        }
        return len;
    }

    // output helpers

    void emitLiteral(uint8_t byte) {
        onSymbol(LZ77Symbol{false, byte, 0, 0});
    }

    void emitMatch(uint16_t length, uint16_t distance) {
        onSymbol(LZ77Symbol{true, 0, distance, length});
    }
};
