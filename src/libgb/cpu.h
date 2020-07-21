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

gb_cpu_t *gb_cpu_new(gb_bus_t *bus);

const char *gb_cpu_strerr(gb_cpu_t *cpu);

void gb_cpu_set_log_cb(gb_cpu_t *cpu, gb_log_fn_t cb, void *data);

#ifdef __cplusplus
};
#endif

#endif