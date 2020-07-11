//
// Created by chris on 6/26/20.
//

#ifndef GAMEBOY_GB_H
#define GAMEBOY_GB_H

#ifdef __cplusplus
extern "C" {
#endif

#define GB_ERROR_BUFFER_SIZE 256

#include <stdbool.h>

struct gb_memory_t;
struct gb_ppu_t;
struct gb_cpu_t;
struct gb_cartridge_t;

typedef struct gb_memory_t gb_memory_t;
typedef struct gb_ppu_t gb_ppu_t;
typedef struct gb_cpu_t gb_cpu_t;
typedef struct gb_cartridge_t gb_cartridge_t;

typedef struct gb_console
{
    gb_memory_t *memory;
    gb_ppu_t *ppu;
    gb_cpu_t *cpu;
    gb_cartridge_t *cartridge;

    const char *err;
} gb_console_t;

const char *gb_console_strerr(gb_console_t *console);

bool gb_console_err(gb_console_t *console);

gb_console_t *gb_console_new(const char *cartridge_path);

void gb_console_run(gb_console_t *console);

#ifdef __cplusplus
};
#endif

#endif //GAMEBOY_GB_H
