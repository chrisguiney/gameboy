//
// Created by chris on 6/26/20.
//

#ifndef GAMEBOY_CARTRIDGE_H
#define GAMEBOY_CARTRIDGE_H

#include "gb.h"

#ifdef __cplusplus
extern "C" {
#endif

struct gb_cartridge_t;
typedef struct gb_cartridge_t gb_cartridge_t;

const char *gb_cartridge_strerr(gb_cartridge_t *cartridge);

bool gb_cartridge_load(gb_console_t *console, const char *path);

const char* gb_cartridge_filename(gb_console_t *console);

#ifdef __cplusplus
};
#endif

#endif //GAMEBOY_CARTRIDGE_H
