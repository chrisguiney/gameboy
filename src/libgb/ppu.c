//
// Created by chris on 7/7/20.
//

#include "ppu.h"
#include "memory.h"

#include <stdlib.h>

struct gb_ppu_t
{
    gb_memory_t *memory;
};

void gb_ppu_run(gb_ppu_t *ppu)
{
    ppu->memory->address_space[0xFF44]++;
    ppu->memory->address_space[0xFF44] = ppu->memory->address_space[0xFF44] % 153;
}

gb_ppu_t *gb_ppu_new(gb_memory_t* memory)
{
    gb_ppu_t *ppu = calloc(1, sizeof(gb_ppu_t));
    ppu->memory = memory;
    return ppu;
}