#pragma once

#include <cstddef>
#include <cstdint>

constexpr size_t HUFFMAN_BLOCK_SIZE = 16384;
constexpr size_t HUFFMAN_VALUE_COUNT = 286;
constexpr size_t HUFFMAN_LENGTH_COUNT = 30;

// RFC 1951 caps every Huffman code at 15 bits (lit/len + distance), and the
// code-length alphabet at 7 bits.
constexpr int HUFFMAN_MAX_BITS = 15;

struct LengthCode {
    uint16_t base;
    uint8_t extra_bits;
};
// index 0 corresponds to code 257, index 28 to code 285
constexpr LengthCode LENGTH_INFO[] = {
    {3, 0}, {4, 0}, {5, 0}, {6, 0}, {7, 0}, {8, 0}, {9, 0}, {10, 0}, // 257-264
    {11, 1}, {13, 1}, {15, 1}, {17, 1},                              // 265-268
    {19, 2}, {23, 2}, {27, 2}, {31, 2},                              // 269-272
    {35, 3}, {43, 3}, {51, 3}, {59, 3},                              // 273-276
    {67, 4}, {83, 4}, {99, 4}, {115, 4},                             // 277-280
    {131, 5}, {163, 5}, {195, 5}, {227, 5},                          // 281-284
    {258, 0}                                                         // 285
};

struct DistanceCode {
    uint32_t base;
    uint8_t extra_bits;
};

// rfc1951 3.2.5
// index 0 corresponds to code 0, index 29 to code 29
const DistanceCode DIST_INFO[] = {
    {1, 0}, {2, 0}, {3, 0}, {4, 0},      // 0-3    (1-4)
    {5, 1}, {7, 1},                      // 4-5    (5-8)
    {9, 2}, {13, 2},                     // 6-7    (9-16)
    {17, 3}, {25, 3},                    // 8-9    (17-32)
    {33, 4}, {49, 4},                    // 10-11  (33-64)
    {65, 5}, {97, 5},                    // 12-13  (65-128)
    {129, 6}, {193, 6},                  // 14-15  (129-256)
    {257, 7}, {385, 7},                  // 16-17  (257-512)
    {513, 8}, {769, 8},                  // 18-19  (513-1024)
    {1025, 9}, {1537, 9},                // 20-21  (1025-2048)
    {2049, 10}, {3073, 10},              // 22-23  (2049-4096)
    {4097, 11}, {6145, 11},              // 24-25  (4097-8192)
    {8193, 12}, {12289, 12},             // 26-27  (8193-16384)
    {16385, 13}, {24577, 13}             // 28-29  (16385-32768)
};
