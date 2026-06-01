#pragma once

#include <cstddef>

constexpr size_t LZ77_WINDOW_SIZE = 32768;
constexpr int LZ77_MIN_MATCH_LEN = 3;
constexpr size_t LZ77_MAX_MATCH_LEN = 256;
constexpr int HASH_SIZE = 1 << 15;
