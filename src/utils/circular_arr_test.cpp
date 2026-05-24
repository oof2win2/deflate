#include "circular_arr.hpp"
#include <gtest/gtest.h>

// Demonstrate some basic assertions.
TEST(CircularArr, BasicRW) {
    CircularArray<int> data(4);
    data.push(1);
    EXPECT_EQ(data.len(), 1);
    EXPECT_EQ(data.get_i(0), 1);

    EXPECT_EQ(data.get_i(0), 1);
}

TEST(CircularArr, Wrap) {
    CircularArray<int> data(4);
    data.push(1);
    data.push(2);
    data.push(3);
    data.push(4);

    EXPECT_EQ(data.len(), 4);

    EXPECT_EQ(data.get_i(0), 1);
    EXPECT_EQ(data.get_i(1), 2);
    EXPECT_EQ(data.get_i(2), 3);
    EXPECT_EQ(data.get_i(3), 4);

    data.push(5);
    data.push(6);
    data.push(7);

    EXPECT_EQ(data.len(), 4);
    EXPECT_EQ(data.get_i(0), 4);
    EXPECT_EQ(data.get_i(1), 5);
    EXPECT_EQ(data.get_i(2), 6);
    EXPECT_EQ(data.get_i(3), 7);
}


struct Point {
    int x;
    int y;
    // overload eq for easy tests
    bool operator==(const Point& other) const {
        return x == other.x && y == other.y;
    }
};

TEST(CircularArr, Struct) {
    CircularArray<Point> data(4);
    data.push(Point {1, 2});
    data.push(Point {2, 3});

    EXPECT_EQ(data.len(), 2);

    EXPECT_EQ(data.get_i(0), (Point {1, 2}));
    EXPECT_EQ(data.get_i(1), (Point {2, 3}));
}
