//
// Created by chris on 6/26/20.
//

#include "cartridge.h"
#include "memory.h"

#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

static const size_t GB_CARTRIDGE_PAGE_SIZE = 0x4000; /* 16384 */

typedef struct gb_cartridge_t
{
    FILE *fh;
    const char *filename;
    const char *err;
} gb_cartridge_t;

static void gb_cartridge_set_errno(gb_cartridge_t *cartridge, int no)
{
    // already in an error state, don't poke at things
    if(cartridge->err)
    {
        return;
    }
    char *err = strerror(no);
    char *cpy = calloc(strlen(err), 1);
    strcpy(cpy, err);

    cartridge->err = cpy;
}

static bool gb_cartridge_read_page(gb_cartridge_t *cartridge, uint8_t *dst, int pageno)
{
    ssize_t remaining = GB_CARTRIDGE_PAGE_SIZE;
    do
    {
        errno = 0;
        ssize_t read = pread(fileno(cartridge->fh), dst, GB_CARTRIDGE_PAGE_SIZE, pageno * GB_CARTRIDGE_PAGE_SIZE);
        if (read < 0)
        {
            gb_cartridge_set_errno(cartridge, errno);
            return false;
        }

        if(read == 0)
        {
            return true;
        }

        remaining -= read;

    } while (remaining);

    return true;
}

const char *gb_cartridge_strerr(gb_cartridge_t *cartridge)
{
    return cartridge->err;
}

bool gb_cartridge_load(gb_console_t *console, const char *path)
{
    console->cartridge = calloc(sizeof *console->cartridge, 1);

    char *pathcpy = calloc(1, strlen(path) + 1);
    strcpy(pathcpy, path);

    console->cartridge->filename = pathcpy;

    errno = 0;
    console->cartridge->fh = fopen(path, "r");
    if (!console->cartridge->fh)
    {
        gb_cartridge_set_errno(console->cartridge, errno);
        return false;
    }

    // read pages into memory
    if(!gb_cartridge_read_page(console->cartridge, console->memory->restart_interrupt_vectors, 0))
    {
        return false;
    }

    if(!gb_cartridge_read_page(console->cartridge, console->memory->rom_bank, 1))
    {
        return false;
    }

    return true;
}

const char *gb_cartridge_filename(gb_console_t *console)
{
    return console->cartridge->filename;
}
