#ifndef GAMEBOY_CPU_H
#define GAMEBOY_CPU_H

#include "gb.h"

#ifdef __cplusplus
#include <cstdint>
#include <cstdbool>
#else
#include <stdint.h>
#include <stdbool.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

struct gb_cpu_t;
typedef struct gb_cpu_t gb_cpu_t;

typedef enum gb_cpu_interrupt_t {
    GB_CPU_INTERRUPT_VBLANK   = 0x0,
    GB_CPU_INTERRUPT_LCD_STAT = 0x1,
    GB_CPU_INTERRUPT_TIMER    = 0x2,
    GB_CPU_INTERRUPT_SERIAL   = 0x3,
    GB_CPU_INTERRUPT_JOYPAD   = 0x4,
    GB_CPU_INTERRUPT_COUNT    = 0x5,
} gb_cpu_interrupt_t;

typedef void(*gb_cpu_interrupt_handler_t)(gb_cpu_t*, gb_cpu_interrupt_t);

/*
 * bit testing utilities
 */

bool gb_cpu_bit_isset(uint8_t x, uint8_t n);
uint8_t gb_cpu_bit_set_cond(uint8_t x, uint8_t n, bool v);
uint8_t gb_cpu_bit_set(uint8_t x, uint8_t n);
uint8_t gb_cpu_bit_clr(uint8_t x, uint8_t n);

/*
 * Read only register accessors
 */
uint16_t gb_cpu_get_reg_af(gb_cpu_t *cpu);
uint16_t gb_cpu_get_reg_bc(gb_cpu_t *cpu);
uint16_t gb_cpu_get_reg_de(gb_cpu_t *cpu);
uint16_t gb_cpu_get_reg_hl(gb_cpu_t *cpu);

uint16_t gb_cpu_get_pc(gb_cpu_t *cpu);
uint16_t gb_cpu_get_sp(gb_cpu_t *cpu);

uint16_t gb_cpu_daa(uint8_t input, bool sub, bool half, bool carry, bool *set_carry);

void gb_cpu_step(gb_cpu_t *cpu);
void gb_cpu_run(gb_cpu_t *cpu);

gb_cpu_t *gb_cpu_new(gb_memory_t *memory, gb_ppu_t *ppu);

const char *gb_cpu_strerr(gb_cpu_t *cpu);

void gb_cpu_set_log_cb(gb_cpu_t *cpu, gb_log_fn_t cb, void *data);

#ifdef __cplusplus
};
#endif

#endif