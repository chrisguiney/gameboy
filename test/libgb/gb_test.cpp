//
// Created by chris on 6/29/20.
//

#include <gtest/gtest.h>
#include <libgb/gb.h>

#include <sstream>

void run_blargg_test(const char *path)
{
    auto gb = gb_console_new(path);
    ASSERT_FALSE(gb_console_err(gb)) << gb_console_strerr(gb) << std::endl;

    std::stringstream ss;
    auto read  = [](void *ctx) -> uint8_t { return 0; };
    auto write = [](void *ctx, uint8_t data)
    {
        auto ss = static_cast<std::stringstream*>(ctx);
        char str[2] = {char(data), 0};
        (*ss) << (const char *)(&str);
    };

    gb_console_connect_serial(gb, (void *)(&ss), read, write);

    for (int i = 0; i < 10000000; i++)
        gb_console_step(gb);
    fflush(nullptr);

    auto serial_output = ss.str();
    std::cerr << serial_output  << std::endl;

    auto msg = gb_console_strerr(gb);
    ASSERT_FALSE(gb_console_err(gb)) << msg << std::endl;
    ASSERT_NE(serial_output.find("Passed"), std::string::npos);
}

void run_mooneye_test(const char *path)
{
    auto gb = gb_console_new(path);

    ASSERT_FALSE(gb_console_err(gb)) << gb_console_strerr(gb) << std::endl;

    for (int i = 0; i < 1000000; i++)
    {
        gb_console_step(gb);
    };

    fflush(nullptr);

    auto msg = gb_console_strerr(gb);
    ASSERT_FALSE(gb_console_err(gb)) << msg << std::endl;
}

TEST(test_blargg, cpu_instrs_01)
{
   run_blargg_test("/home/chris/roms/gb-test-roms/cpu_instrs/individual/01-special.gb");
}


TEST(test_blargg, cpu_instrs_03)
{
    run_blargg_test("/home/chris/roms/gb-test-roms/cpu_instrs/individual/03-op sp,hl.gb");
}


TEST(test_blargg, cpu_instrs_07)
{
    run_blargg_test("/home/chris/roms/gb-test-roms/cpu_instrs/individual/07-jr,jp,call,ret,rst.gb");
}


TEST(test_blargg, cpu_instrs_09)
{
    run_blargg_test("/home/chris/roms/gb-test-roms/cpu_instrs/individual/09-op r,r.gb");
}

TEST(test_mooneye, daa)
{
    run_mooneye_test("/home/chris/roms/mooneye-gb/gekkio.fi/files/mooneye-gb/latest/tests/acceptance/instr/daa.gb");
}