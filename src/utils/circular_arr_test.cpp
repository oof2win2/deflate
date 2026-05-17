#include "circular_arr.hpp"
#include <gtest/gtest.h>

// Demonstrate some basic assertions.
TEST(CircularArr, BasicRW) {
    CircularArray* data = new CircularArray(4);
    data->append(1);
    EXPECT_EQ(data->len(), 1);
    EXPECT_EQ(data->get_i(0), 1);

    EXPECT_EQ(data->get_i(0), 1);
}

TEST(CircularArr, Pop) {
    CircularArray* data = new CircularArray(4);
    data->append(1);
    data->append(2);
    data->append(3);

    EXPECT_EQ(data->len(), 3);

    EXPECT_EQ(data->get_i(0), 1);

    EXPECT_EQ(data->pop_front(), 1);

    EXPECT_EQ(data->get_i(0), 2);
    EXPECT_EQ(data->get_i(1), 3);

    EXPECT_EQ(data->get_i(1), 3);

    EXPECT_EQ(data->pop(), 3);
    EXPECT_EQ(data->get_i(0), 2);
}

TEST(CircularArr, Wrap) {
    CircularArray* data = new CircularArray(4);
    data->append(1);
    data->append(2);
    data->append(3);
    data->append(4);

    EXPECT_EQ(data->len(), 4);

    EXPECT_EQ(data->get_i(0), 1);
    EXPECT_EQ(data->get_i(1), 2);
    EXPECT_EQ(data->get_i(2), 3);
    EXPECT_EQ(data->get_i(3), 4);

    EXPECT_EQ(data->pop_front(), 1);
    EXPECT_EQ(data->pop_front(), 2);
    EXPECT_EQ(data->pop_front(), 3);


    EXPECT_EQ(data->get_i(0), 4);
    data->append(5);
    data->append(6);
    data->append(7);

    EXPECT_EQ(data->len(), 4);
    EXPECT_EQ(data->pop_front(), 4);
    EXPECT_EQ(data->pop_front(), 5);
    EXPECT_EQ(data->pop_front(), 6);
    EXPECT_EQ(data->pop_front(), 7);
}
