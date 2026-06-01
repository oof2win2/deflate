#pragma once

#include "../utils/fnv1a.hpp"
#include "shared.hpp"
#include "consts.hpp"
#include <cstdint>
#include <vector>

struct Match {
    uint16_t length;   // How many bytes match
    uint16_t distance; // How far back the match is
};

struct LZ77Compressor {
public:
    LZ77Compressor(std::vector<uint8_t> data) {
        this->data = data;
        this->size = data.size();
        std::fill(std::begin(head), std::end(head), -1);
        std::fill(std::begin(prev), std::end(prev), -1);
        cursor = 0;
    }

    bool processNext() {
        if (cursor >= data.size()) return false;

        // not enough bytes remaining to form a match - emit as literal
        if (size - cursor < LZ77_MIN_MATCH_LEN) {
            outputBuffer.push_back({false, data[cursor], 0, 0});
            cursor++;
            return true;
        }

        // compute the hash for this position
        uint32_t posHash = this->hash_pos(cursor);

        // search for matches BEFORE updating the chain
        Match bestMatch = this->findLongestMatch(cursor, posHash);

        // now update the hash chain
        prev[cursor % LZ77_WINDOW_SIZE] = head[posHash]; // current pos points back to old head
        head[posHash] = cursor; // new head is current pos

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
	std::vector<uint8_t> data; // The raw file data
    size_t cursor;
    size_t size;
    // head[h]         = most recent pos with hash h
    std::array<int, HASH_SIZE> head;
    // prev[pos % LZ77_WINDOW_SIZE] = previous pos with same hash
    std::array<int, LZ77_WINDOW_SIZE> prev;

    std::vector<LZ77Symbol> outputBuffer;


	uint32_t hash_pos(const size_t pos) const {
		// we use fnv-1a hashing. could use siphash but fnv-1a is faster and we'll be computing it a LOT

		// we mask it to HASH_SIZE-1 so that it fits into 15 bits
		return fnv1a(this->data, pos, LZ77_MIN_MATCH_LEN) & (HASH_SIZE - 1);
	}

	int measure_match(int current_position, int match_position) const {
		// size-current_position, since we can't search to the end of the buffer
		// this is so that data[current_position + len] doesn't walk off to OOB
		size_t max_len = std::min(LZ77_MAX_MATCH_LEN, this->size - current_position);
		int len = 0;

		while (len < max_len) {
			if (data[current_position + len] != data[match_position + len]) break;
			len++;
		}

		return len;
	}

    /**
     * find the longest match from the current cursor position in the match buffer
     */
    Match findLongestMatch(size_t currenPosition, uint32_t posHash) const {
        uint16_t best_len = LZ77_MIN_MATCH_LEN - 1;
        uint16_t best_dist = 0;
        int steps_taken = 0;

        // first we check if head[poshash] is a match
        int currentMatch = this->head[posHash];


        while(currentMatch != -1) {
        	if (currentMatch + LZ77_WINDOW_SIZE < currenPosition) break;
         	if (steps_taken > LZ77_MAX_MATCH_LEN) break; // the chain is too long so break

          	int len = measure_match(currenPosition, currentMatch);
           	if (len > best_len) {
	           	best_len = len;
             	best_dist = currenPosition - currentMatch;
            }

          	if (best_len == LZ77_MAX_MATCH_LEN) break; // chain is max length, we return

           	currentMatch = this->prev[currentMatch % LZ77_WINDOW_SIZE];
            steps_taken++;
        }

        if (best_len >= LZ77_MIN_MATCH_LEN)
	        return Match {best_len, best_dist};
        return Match {0, 0};
    }
};
