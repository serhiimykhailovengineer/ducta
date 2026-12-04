#include "ducta/Core/Types/Vector.hpp"

#include <gtest/gtest.h>

TEST(VectorTest, erase_existing_and_missing)
{
    auto values = ducta::makeVector<int, 3>(1, 2, 3);

    EXPECT_TRUE(ducta::erase(values, 2));
    ASSERT_EQ(values.size(), 2u);
    EXPECT_EQ(values[0], 1);
    EXPECT_EQ(values[1], 3);

    EXPECT_FALSE(ducta::erase(values, 2));
    EXPECT_EQ(values.size(), 2u);
}
