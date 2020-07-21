//
// Created by chris on 7/7/20.
//

#include "ppu.h"
#include "bus.h"

#include <stdlib.h>
#include <stdio.h>

typedef enum gb_ppu_mode_t
{
    GB_PPU_MODE_HBLANK    = 0,
    GB_PPU_MODE_VBLANK    = 1,
    GB_PPU_MODE_SCAN_OAM  = 2,
    GB_PPU_MODE_SCAN_VRAM = 3,
    GB_PPU_MODE_COUNT,
} gb_ppu_mode_t;

/*
 * cpu clock cycles per ppu mode
 * timings from http://imrannazar.com/GameBoy-Emulation-in-JavaScript:-GPU-Timings
 */
const uint32_t gb_ppu_timings[] = {
    204,  /* GB_PPU_MODE_HBLANK */
    4560, /* GB_PPU_MODE_VBLANK */
    80,   /* GB_PPU_MODE_SCAN_OAM */
    172,  /* GB_PPU_MODE_SCAN_VRAM */
};

struct gb_ppu_t
{
    gb_bus_t       *bus;
    gb_ppu_mode_t   mode;        /* current mode */
    uint16_t        mode_cycles; /* number of cycles in current mode */
    uint8_t         scanline;    /* current scanline */
    uint8_t         display[256 * 256]; /* display buffer */
};

static void gb_ppu_next_mode(gb_ppu_t *ppu)
{
    ppu->mode_cycles = 0;

    switch(ppu->mode)
    {
        case GB_PPU_MODE_HBLANK:
            /* scanlines 144 through 153 are in vblank */
            ppu->mode = ppu->scanline >= 144 ? GB_PPU_MODE_VBLANK : GB_PPU_MODE_SCAN_OAM;
            ppu->scanline++;
            break;
        case GB_PPU_MODE_VBLANK:
            ppu->scanline = 0;
            ppu->mode = GB_PPU_MODE_SCAN_OAM;
            break;
        case GB_PPU_MODE_SCAN_OAM:
            ppu->mode = GB_PPU_MODE_SCAN_VRAM;
            break;
        case GB_PPU_MODE_SCAN_VRAM:
            ppu->mode = GB_PPU_MODE_HBLANK;
            break;
        default:
            abort();
            break;
    }

}

static uint32_t gb_ppu_remaining_cycles(gb_ppu_t *ppu)
{
    return gb_ppu_timings[ppu->mode] - ppu->mode_cycles;
}


void gb_ppu_step(gb_ppu_t *ppu)
{
    if(!gb_ppu_remaining_cycles(ppu))
    {
        gb_ppu_next_mode(ppu);
    }

    __attribute__((unused)) const char *modestr = NULL;
    switch(ppu->mode)
    {
        case GB_PPU_MODE_HBLANK: modestr = "HBLANK";
            break;
        case GB_PPU_MODE_VBLANK: modestr = "VBLANK";
            break;
        case GB_PPU_MODE_SCAN_OAM: modestr = "SCAN OAM";
            break;
        case GB_PPU_MODE_SCAN_VRAM: modestr = "SCAN VRAM";
            break;
        case GB_PPU_MODE_COUNT:
            break;
    }

    gb_bus_write(ppu->bus, 0xFF44, (gb_bus_read(ppu->bus, 0xFF44)+1) % 153);

    ppu->mode_cycles++;
}

void gb_ppu_bus_step(void *ctx)
{
    gb_ppu_step(ctx);
}

gb_ppu_t *gb_ppu_new(gb_bus_t* bus)
{
    gb_ppu_t *ppu = calloc(1, sizeof(gb_ppu_t));
    ppu->bus = bus;
    gb_bus_register_component(bus, ppu, gb_ppu_bus_step, 0x0000, 0xFFFF);
    return ppu;
}