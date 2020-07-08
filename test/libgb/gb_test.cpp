//
// Created by chris on 6/29/20.
//

#include <gtest/gtest.h>
#include <libgb/gb.h>


TEST(test_gb, test_new_gb)
{
    auto gb = gb_console_new("/home/chris/roms/gb-test-roms/cpu_instrs/individual/01-special.gb");
    ASSERT_FALSE(gb_console_err(gb)) << gb_console_strerr(gb) << std::endl;

    gb_console_run(gb);

    auto msg = gb_console_strerr(gb);
    ASSERT_FALSE(gb_console_err(gb)) << msg << std::endl;
}