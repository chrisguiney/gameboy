//
// Created by chris on 7/20/20.
//

#include "bits.h"
#include "assert.h"

/*
 * gb_bit_isset tests if bit number N is set in byte X
 */
bool gb_bit_isset(uint8_t x, uint8_t n)
{
    assert(n < 8);
    return x & (1u << n);
}

/*
 * gb_bit_set_cond will set bit n if v is 1
 */
uint8_t gb_bit_set_cond(uint8_t x, uint8_t n, bool v)
{
    return v ? gb_bit_set(x, n) : gb_bit_clr(x, n);
}

/*
 * gb_bit_set returns byte X with bit N set to 1
 */
uint8_t gb_bit_set(uint8_t x, uint8_t n)
{
    assert(n < 8);
    return x | 1u << n;
}

uint8_t gb_bit_clr(uint8_t x, uint8_t n)
{
    assert(n < 8);
    return x & ~(1u << n);
}