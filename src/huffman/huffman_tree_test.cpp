#include "huffman_tree.hpp"

#include <bit>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <vector>
#include <gtest/gtest.h>

// classic textbook case: A=5, B=2, C=1, D=1 -> lengths [1, 2, 3, 3]
TEST(HuffmanTree, ClassicShape) {
    uint32_t freqs[] = {5, 2, 1, 1};
    auto bl = build_huffman_tree(freqs, 4);

    ASSERT_EQ(bl.size(), 4u);
    EXPECT_EQ(bl[0], 1);
    EXPECT_EQ(bl[1], 2);
    EXPECT_EQ(bl[2], 3);
    EXPECT_EQ(bl[3], 3);

    // weighted total must be the provably optimal 15 bits
    uint32_t total = 0;
    for (size_t i = 0; i < 4; i++) total += freqs[i] * bl[i];
    EXPECT_EQ(total, 15u);
}

// symbols that never occur must be left out of the alphabet (length 0)
TEST(HuffmanTree, ZeroFreqExcluded) {
    uint32_t freqs[] = {5, 0, 2, 1, 0, 1}; // symbols 1 and 4 absent
    auto bl = build_huffman_tree(freqs, 6);

    ASSERT_EQ(bl.size(), 6u);
    EXPECT_EQ(bl[1], 0);
    EXPECT_EQ(bl[4], 0);

    // remaining symbols keep the same optimal shape as the classic case
    EXPECT_EQ(bl[0], 1);
    EXPECT_EQ(bl[2], 2);
    EXPECT_EQ(bl[3], 3);
    EXPECT_EQ(bl[5], 3);
}

// a single symbol is the whole tree; DEFLATE needs at least 1 bit
TEST(HuffmanTree, SingleSymbol) {
    uint32_t freqs[] = {0, 0, 7};
    auto bl = build_huffman_tree(freqs, 3);

    ASSERT_EQ(bl.size(), 3u);
    EXPECT_EQ(bl[0], 0);
    EXPECT_EQ(bl[1], 0);
    EXPECT_EQ(bl[2], 1);
}

// no symbols at all -> all-zero result, no crash
TEST(HuffmanTree, AllAbsent) {
    uint32_t freqs[] = {0, 0, 0};
    auto bl = build_huffman_tree(freqs, 3);

    EXPECT_EQ(bl, (std::vector<uint8_t>{0, 0, 0}));
}

// equal frequencies produce a balanced tree
TEST(HuffmanTree, EqualFreqBalanced) {
    uint32_t freqs[] = {1, 1, 1, 1};
    auto bl = build_huffman_tree(freqs, 4);

    EXPECT_EQ(bl, (std::vector<uint8_t>{2, 2, 2, 2}));
}

// checking the tree is actually optimal
// exhaustive DP search over subsets to compute the optimal total cost
// (sum of freq_i * depth_i) for a Huffman code. n is kept small so 3^n
// stays cheap. used as a ground truth to check our tree is actually optimal.
static uint64_t optimal_cost(const std::vector<uint32_t>& frequencies) {
    // keep only symbols that actually occur; the DP indexes these
    std::vector<uint32_t> present;
    for (auto freq : frequencies)
        if (freq > 0) present.push_back(freq);

    int num_present = present.size();
    if (num_present == 0) return 0;
    if (num_present == 1) return present[0]; // single symbol -> depth 1

    // each subset of the present symbols is a bitmask (bit i = the i-th present symbol).
    unsigned full_mask = (1u << num_present) - 1;

    // total_freq[subset] = sum of frequencies of the symbols in that subset
    std::vector<uint64_t> total_freq(full_mask + 1, 0);
    // cost[subset] = optimal weighted cost (sum of freq*depth) to code that subset
    std::vector<uint64_t> cost(full_mask + 1, std::numeric_limits<uint64_t>::max());

    for (unsigned subset = 1; subset <= full_mask; subset++) {
        for (int i = 0; i < num_present; i++)
            if (subset & (1u << i)) total_freq[subset] += present[i];
        // a single-symbol subset is a leaf: nothing to split, so its cost is 0
        if (std::popcount(subset) == 1) cost[subset] = 0;
    }

    // recurrence: split `subset` into two non-empty parts that become the left
    // and right subtrees. Every symbol in `subset` then sits one level deeper,
    // which costs total_freq[subset] (one extra bit per symbol); add the optimal
    // cost of each part.
    //   cost[subset] = min over splits  cost[left] + cost[right] + total_freq[subset]
    for (unsigned subset = 1; subset <= full_mask; subset++) {
        if (std::popcount(subset) < 2) continue; // can't split a single symbol
        // iterate every non-empty proper sub-subset as the left part; right is the rest
        for (unsigned left = (subset - 1) & subset; left > 0; left = (left - 1) & subset) {
            unsigned right = subset ^ left;
            uint64_t split_cost = cost[left] + cost[right] + total_freq[subset];
            if (split_cost < cost[subset]) cost[subset] = split_cost;
        }
    }

    return cost[full_mask];
}

// randomized check: our weighted total must equal the optimal cost
// fixed seed -> deterministic across runs.
TEST(HuffmanTree, OptimalFuzz) {
    srand(20260614);
    for (int trial = 0; trial < 1000; trial++) {
        int num_symbols = 2 + rand() % 11; // 2..12 symbols
        std::vector<uint32_t> freqs(num_symbols);
        for (auto& freq : freqs) freq = rand() % 20;

        auto lengths = build_huffman_tree(freqs.data(), num_symbols);
        ASSERT_EQ(lengths.size(), freqs.size());

        uint64_t actual_cost = 0;
        for (size_t i = 0; i < freqs.size(); i++) actual_cost += lengths[i] * freqs[i];
        EXPECT_EQ(actual_cost, optimal_cost(freqs)) << "non-optimal tree for trial " << trial;
    }
}
