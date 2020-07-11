//
// Created by chris on 6/26/20.
//

#include "gb.h"
#include "memory.h"
#include "cpu.h"
#include "cartridge.h"
#include "ppu.h"

#include <string.h>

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
    console->ppu          = gb_ppu_new();
    console->cpu          = gb_cpu_new(console->memory, console->ppu);

    gb_cartridge_load(console, cartridge_path);

    return console;
}

void gb_console_run(gb_console_t *console)
{
    gb_cpu_run(console->cpu);
}