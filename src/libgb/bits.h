//
// Created by chris on 7/20/20.
//

#ifndef GAMEBOY_BITS_H
#define GAMEBOY_BITS_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool gb_bit_isset(uint8_t x, uint8_t n);

uint8_t gb_bit_set_cond(uint8_t x, uint8_t n, bool v);

uint8_t gb_bit_set(uint8_t x, uint8_t n);

uint8_t gb_bit_clr(uint8_t x, uint8_t n);

#ifdef __cplusplus
};
#endif

#endif //GAMEBOY_BITS_H
