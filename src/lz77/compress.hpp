#pragma once

#include "../utils/circular_arr.hpp"
#include "shared.hpp"
#include <cstdint>
#include <vector>

struct Match {
    uint16_t length;   // How many bytes match
    uint16_t distance; // How far back the match is
};

struct LZ77Compressor {
private:
    std::vector<uint8_t> data; // The raw file data
    CircularArray<uint8_t>* matchWindow;
    size_t cursor;

    std::vector<LZ77Symbol> outputBuffer;

public:
    LZ77Compressor(std::vector<uint8_t> data) {
        this->data = data;
        cursor = 0;
    }

    bool processNext() {
        if (cursor >= data.size()) return false;

        Match bestMatch = this->findLongestMatch(cursor);

        if (bestMatch.length >= 3) {
            // push match to output
            outputBuffer.push_back({true, 0, bestMatch.length, bestMatch.distance});
            // move cursor to skip the match
            cursor += bestMatch.length;
        } else {
            // push literal to output
            outputBuffer.push_back({false, data[cursor], 0, 0});
            cursor++;
        }
        return true;
    }

    void processAll() {

        bool hasNext = true;
        do {
            hasNext = this->processNext();
        } while (hasNext);
    }

    std::vector<LZ77Symbol>& getOutput() {
        return this->outputBuffer;
    }

private:
    /**
     * find the longest match from the current cursor position in the match buffer
     */
    Match findLongestMatch(size_t currentPos) const {
        Match best = {0, 0}; // length, distance

        size_t windowStart = (currentPos > 32768) ? currentPos - 32768 : 0;

        // check every starting position in the window
        for (size_t i = windowStart; i < currentPos; ++i) {
            size_t length = 0;
            // count how many bytes match
            while (length < 258 &&
                   (currentPos + length) < data.size() &&
                   data[i + length] == data[currentPos + length]) {
                length++;
            }

            if (length >= 3 && length > best.length) {
                best.length = length;
                best.distance = (size_t)(currentPos - i);
            }
        }
        return best;
    }
};
