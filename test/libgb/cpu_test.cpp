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
    auto cpu = gb_cpu_new(NULL, NULL);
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

TEST(test_cpu, test_daa)
{
    auto tests = std::vector<std::tuple<uint8_t, uint8_t, bool, bool, bool, bool>>{
        /* in, want, sub, half, carry, want_carry */
        {0x9A, 0x00, false, false, false, true},
        {0x00, 0x60, false, false, true, true},
        {0x7A, 0x1A, true, false, true, true},

        /*
         *  DAA; sp: 0xDFFD; a: 0x00 f: 0x50 b: 0x12 c: 0x00 d: 0x00 e: 0x50 l: 0x40 af: 0x0050 bc: 0x1200 de: 0x0050 hl: 0xFF40 z: 0 n: 1 h: 0 c: 1
         */
        {0x00, 0xA0, true, false, true, true},


        {0x60, 0x00, true, false, true, true},

        {0x61, 0x01, true, false, true, true},
    };

    auto i = 0;
    for(const auto& test : tests) {
        auto [in, want, sub, half, carry, want_carry] = test;

        auto set_carry = false;
        auto result = gb_cpu_daa(in, sub, half, carry, &set_carry);

        ASSERT_EQ(result, want) << "result for test " << i << " is incorrect";
        ASSERT_EQ(set_carry, want_carry) << "carry for test " << i << " is incorrect";
        ++i;
    }
}