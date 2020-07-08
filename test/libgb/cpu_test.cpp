//
// Created by chris on 6/26/20.
//

#include <gtest/gtest.h>

#include <libgb/cpu.h>

TEST(test_cpu, hello_world)
{
    ASSERT_TRUE(true);
}

TEST(test_cpu, new_cpu)
{
    auto cpu = gb_cpu_new(NULL);
}

TEST(test_cpu, test_masking)
{
    uint16_t x;
    uint8_t y;

    x = 0x0100u;
    ASSERT_EQ(x & 0xFFu, 0x00);

    y = 0x01;
    ASSERT_EQ(y + (x & 0xFFu), 0x01);

    x = 0xF0;
    ASSERT_EQ(y + (x & 0xFFu), 0xF1);

    x = 0xFFF;
    ASSERT_EQ(x & 0xFFu, 0x0FF);

}

TEST(test_cpu, test_bit_utils)
{
    uint8_t x = 1;

    ASSERT_TRUE(gb_cpu_bit_isset(x, 0));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 1));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 2));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 3));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 4));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 5));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 6));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 7));

    x = gb_cpu_bit_clr(x, 0);
    ASSERT_FALSE(gb_cpu_bit_isset(x, 0));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 1));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 2));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 3));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 4));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 5));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 6));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 7));

    x = gb_cpu_bit_set(x, 3);
    ASSERT_FALSE(gb_cpu_bit_isset(x, 0));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 1));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 2));
    ASSERT_TRUE(gb_cpu_bit_isset(x, 3));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 4));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 5));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 6));
    ASSERT_FALSE(gb_cpu_bit_isset(x, 7));

    x = 0b0;
    ASSERT_FALSE(gb_cpu_bit_isset(gb_cpu_bit_set_cond(x, 0, false), 0));
    ASSERT_TRUE(gb_cpu_bit_isset(gb_cpu_bit_set_cond(x, 0, true), 0));

    x = 0b1;

    ASSERT_TRUE(gb_cpu_bit_isset(gb_cpu_bit_set_cond(x, 0, false), 0));
}