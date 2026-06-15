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

// --- length limiting (DEFLATE's 15-bit / 7-bit caps) ---

// Check that a length assignment forms a valid complete prefix code (Kraft sum
// == 1) with every present symbol in [1, max_length] and every absent one 0.
static ::testing::AssertionResult lengthsAreValidCode(
        const std::vector<uint8_t>& bl, const std::vector<uint32_t>& freqs,
        uint8_t max_length, int max_bits_for_kraft = 15) {
    // Kraft sum using integer arithmetic scaled by 2^max_bits_for_kraft.
    uint64_t kraft_num = 0;
    uint64_t one = uint64_t(1) << max_bits_for_kraft;
    for (size_t i = 0; i < bl.size(); i++) {
        if (freqs[i] == 0) {
            if (bl[i] != 0)
                return ::testing::AssertionFailure() << "absent symbol " << i << " has length " << int(bl[i]);
            continue;
        }
        if (bl[i] < 1 || bl[i] > max_length)
            return ::testing::AssertionFailure()
                   << "symbol " << i << " has length " << int(bl[i]) << " outside [1," << int(max_length) << "]";
        kraft_num += one >> bl[i];
    }
    if (kraft_num != one)
        return ::testing::AssertionFailure()
               << "Kraft sum is " << double(kraft_num) / double(one) << " (expected 1.0)";
    return ::testing::AssertionSuccess();
}

// Fibonacci-distributed frequencies are the Huffman worst case for tree depth:
// with n such symbols the optimal tree is a caterpillar of depth n-1, so 17
// symbols overflow DEFLATE's 15-bit cap. The limiter must keep every code in
// [1,15] while still producing a complete prefix code.
TEST(HuffmanTree, LengthLimited) {
    // 17 Fibonacci weights -> optimal depth 16 > 15.
    std::vector<uint32_t> freqs;
    uint32_t a = 1, b = 1;
    for (int i = 0; i < 17; i++) {
        freqs.push_back(a);
        uint32_t next = a + b;
        a = b; b = next;
    }

    auto bl = build_huffman_tree(freqs.data(), 17, 15);
    ASSERT_EQ(bl.size(), 17u);
    EXPECT_TRUE(lengthsAreValidCode(bl, freqs, 15));

    // sanity: the most frequent symbol gets one of the shortest codes.
    uint16_t max_freq_sym = 16;  // largest Fibonacci weight is the last symbol
    EXPECT_LE(bl[max_freq_sym], bl[0]);
}

// Length limiting must work for the 7-bit code-length alphabet too.
TEST(HuffmanTree, LengthLimited7Bits) {
    // 12 Fibonacci-ish symbols easily exceed a 7-bit cap.
    std::vector<uint32_t> freqs;
    uint32_t a = 1, b = 1;
    for (int i = 0; i < 12; i++) {
        freqs.push_back(a);
        uint32_t next = a + b;
        a = b; b = next;
    }
    auto bl = build_huffman_tree(freqs.data(), 12, 7);
    ASSERT_EQ(bl.size(), 12u);
    EXPECT_TRUE(lengthsAreValidCode(bl, freqs, 7));
}

// randomized check: over realistic DEFLATE alphabet sizes, the limiter always
// produces a valid complete code within the cap. The three alphabets DEFLATE
// actually uses are the literal/length codes (<= 286, cap 15), the distance
// codes (<= 30, cap 15) and the code-length codes (<= 19, cap 7).
TEST(HuffmanTree, LengthLimitedFuzz) {
    srand(20260614);
    struct Case { int max_symbols; uint8_t max_length; };
    const Case cases[] = {
        {286, 15},   // literal/length
        {30, 15},    // distance
        {19, 7},     // code-length
    };
    for (int trial = 0; trial < 3000; trial++) {
        Case c = cases[trial % 3];
        int num_symbols = 2 + rand() % (c.max_symbols - 2);
        std::vector<uint32_t> freqs(num_symbols);
        // skew the distribution (some symbols much rarer than others) so that
        // overflow actually triggers fairly often
        for (auto& f : freqs) f = (rand() % 100 == 0) ? 1u : uint32_t(rand() % 50 + 1);

        auto bl = build_huffman_tree(freqs.data(), num_symbols, c.max_length);
        ASSERT_EQ(bl.size(), freqs.size());
        EXPECT_TRUE(lengthsAreValidCode(bl, freqs, c.max_length))
            << "invalid code for trial " << trial << " (n=" << num_symbols
            << ", max=" << int(c.max_length) << ")";
    }
}

// build_huffman_table returns the code lengths together with their canonical
// codes. Check the codes are a valid prefix-free set (no code is a prefix of
// another) and that the lengths match what build_huffman_tree produces.
TEST(HuffmanTree, CanonicalCodesFromTable) {
    uint32_t freqs[] = {5, 2, 1, 1, 0, 3};
    constexpr int n = 6;
    auto bl = build_huffman_tree(freqs, n);
    HuffmanTable table = build_huffman_table(freqs, n);

    ASSERT_EQ(table.bit_lengths.size(), n);
    ASSERT_EQ(table.codes.size(), n);
    EXPECT_EQ(table.bit_lengths, bl);

    // collect present (length, code) pairs; each canonical code must be unique
    // and no code may be a prefix of a shorter-or-equal-length code.
    std::vector<std::pair<uint8_t, uint16_t>> codes;
    for (int i = 0; i < n; i++) {
        if (table.bit_lengths[i] == 0) continue;
        codes.emplace_back(table.bit_lengths[i], table.codes[i]);
    }
    for (size_t i = 0; i < codes.size(); i++)
        for (size_t j = 0; j < codes.size(); j++) {
            if (i == j) continue;
            auto [li, ci] = codes[i];
            auto [lj, cj] = codes[j];
            // MSB-first canonical codes: the longer one's top bits (shifted)
            // must not equal the shorter one. Reverse to compare as the encoder
            // would (bit-reversed), but here codes are already MSB-first, so a
            // prefix check shifts the longer code right.
            if (li <= lj) continue;  // only check when i is shorter
            // is ci a prefix of cj (cj's top li bits == ci)?
            uint16_t top = cj >> (lj - li);
            EXPECT_NE(top, ci) << "code " << i << " is a prefix of code " << j;
        }
}
