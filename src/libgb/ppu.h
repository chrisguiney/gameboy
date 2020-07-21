//
// Created by chris on 7/7/20.
//

#ifndef GAMEBOY_PPU_H
#define GAMEBOY_PPU_H

#include "gb.h"

#ifdef __cplusplus
extern "C" {
#endif

void gb_ppu_step(gb_ppu_t *ppu);

gb_ppu_t *gb_ppu_new(gb_bus_t* bus);

#ifdef __cplusplus
};
#endif


#endif //GAMEBOY_PPU_H
