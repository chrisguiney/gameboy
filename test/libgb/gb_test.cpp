//
// Created by chris on 6/29/20.
//

#include <gtest/gtest.h>
#include <libgb/gb.h>

void run_blargg_test(const char *path)
{
    auto gb = gb_console_new(path);

    ASSERT_FALSE(gb_console_err(gb)) << gb_console_strerr(gb) << std::endl;

    gb_console_run(gb);
    fflush(nullptr);

    auto msg = gb_console_strerr(gb);
    ASSERT_FALSE(gb_console_err(gb)) << msg << std::endl;
}

void run_mooneye_test(const char *path)
{
    auto gb = gb_console_new(path);

    ASSERT_FALSE(gb_console_err(gb)) << gb_console_strerr(gb) << std::endl;

    gb_console_run(gb);
    fflush(nullptr);

    auto msg = gb_console_strerr(gb);
    ASSERT_FALSE(gb_console_err(gb)) << msg << std::endl;
}

TEST(test_blargg, cpu_instrs_01)
{
    auto gb = gb_console_new("/home/chris/roms/gb-test-roms/cpu_instrs/individual/01-special.gb");
    ASSERT_FALSE(gb_console_err(gb)) << gb_console_strerr(gb) << std::endl;

    gb_console_run(gb);

    auto msg = gb_console_strerr(gb);
    ASSERT_FALSE(gb_console_err(gb)) << msg << std::endl;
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