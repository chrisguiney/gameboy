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
#include <stdint.h>
#include <setjmp.h>

struct gb_memory_t;
struct gb_bus_t;
struct gb_component_t;
struct gb_cpu_t;
struct gb_ppu_t;
struct gb_serial_t;
struct gb_cartridge_t;

typedef struct gb_memory_t gb_memory_t;
typedef struct gb_component_t gb_component_t;
typedef struct gb_bus_t gb_bus_t;
typedef struct gb_cpu_t gb_cpu_t;
typedef struct gb_ppu_t gb_ppu_t;
typedef struct gb_serial_t gb_serial_t;
typedef struct gb_cartridge_t gb_cartridge_t;

typedef struct gb_console
{
    gb_memory_t *memory;
    gb_bus_t *bus;
    gb_ppu_t *ppu;
    gb_cpu_t *cpu;
    gb_serial_t *serial;
    gb_cartridge_t *cartridge;
    const char *err;
} gb_console_t;

const char *gb_console_strerr(gb_console_t *console);

bool gb_console_err(gb_console_t *console);

gb_console_t *gb_console_new(const char *cartridge_path);

void gb_console_run(gb_console_t *console);
void gb_console_step(gb_console_t *console);

typedef void (*gb_serial_write_fn_t)(void *ctx, uint8_t payload);
typedef uint8_t (*gb_serial_read_fn_t)(void *ctx);

void gb_console_connect_serial(gb_console_t *console, void *ctx, gb_serial_read_fn_t read, gb_serial_write_fn_t write);

uint16_t gb_console_get_register_af(gb_console_t *console);
uint16_t gb_console_get_register_bc(gb_console_t *console);
uint16_t gb_console_get_register_de(gb_console_t *console);
uint16_t gb_console_get_register_hl(gb_console_t *console);
uint16_t gb_console_get_register_pc(gb_console_t *console);
uint16_t gb_console_get_register_sp(gb_console_t *console);

typedef void (*gb_log_fn_t)(void *data, const char* msg);

void gb_console_set_log_cb(gb_console_t *console, gb_log_fn_t cb, void *data);

#ifdef __cplusplus
};
#endif

#endif //GAMEBOY_GB_H
