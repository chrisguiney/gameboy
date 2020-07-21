//
// Created by chris on 6/26/20.
//

#include "gb.h"
#include "memory.h"
#include "cpu.h"
#include "cartridge.h"
#include "ppu.h"
#include "bus.h"
#include "serial.h"

#include <string.h>
#include <setjmp.h>

static __attribute__((unused)) void gb_console_set_errno(gb_console_t *console, int no)
{
    // already in an error state, don't poke at things
    if(console->err)
    {
        return;
    }
    char *err = strerror(no);
    char *cpy = calloc(strlen(err), 1);
    strcpy(cpy, err);

    console->err = cpy;
}

const char* gb_console_strerr(gb_console_t *console)
{
    if(console->err)
    {
        return console->err;
    }

    const char *err = gb_cpu_strerr(console->cpu);
    if (err)
    {
        return err;
    }

    err = gb_cartridge_strerr(console->cartridge);
    if (err)
    {
        return err;
    }

    return NULL;
}

bool gb_console_err(gb_console_t *console)
{
    return gb_console_strerr(console) != NULL;
}

gb_console_t *gb_console_new(const char *cartridge_path)
{
    gb_console_t *console = calloc(1, sizeof *console);
    console->memory       = gb_memory_new();
    console->bus          = gb_bus_new(console->memory);
    console->cpu          = gb_cpu_new(console->bus);
    console->ppu          = gb_ppu_new(console->bus);

    gb_cartridge_load(console, cartridge_path);

    return console;
}


void gb_console_run(gb_console_t *console)
{
    while(true)
    {
        gb_cpu_step(console->cpu);
    }
}

void gb_console_step(gb_console_t *console)
{
    gb_cpu_step(console->cpu);
}



void gb_console_connect_serial(gb_console_t *console, void *ctx, gb_serial_read_fn_t read, gb_serial_write_fn_t write)
{
    console->serial = gb_serial_new(console->bus, ctx, read, write);
}


uint16_t gb_console_get_register_af(gb_console_t *console)
{
    return gb_cpu_get_reg_af(console->cpu);
}

uint16_t gb_console_get_register_bc(gb_console_t *console)
{
    return gb_cpu_get_reg_bc(console->cpu);
}

uint16_t gb_console_get_register_de(gb_console_t *console)
{
    return gb_cpu_get_reg_de(console->cpu);
}

uint16_t gb_console_get_register_hl(gb_console_t *console)
{
    return gb_cpu_get_reg_de(console->cpu);
}

uint16_t gb_console_get_register_pc(gb_console_t *console)
{
    return gb_cpu_get_pc(console->cpu);
}

uint16_t gb_console_get_register_sp(gb_console_t *console)
{
    return gb_cpu_get_sp(console->cpu);
}

void gb_console_set_log_cb(gb_console_t *console, gb_log_fn_t fn, void *data)
{
    gb_cpu_set_log_cb(console->cpu, fn, data);
}