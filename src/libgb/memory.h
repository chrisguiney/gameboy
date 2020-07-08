#ifndef GAMEBOY_MEMORY_H
#define GAMEBOY_MEMORY_H

# ifdef __cplusplus
extern "C" {
#endif
#include "gb.h"
#include <stdlib.h>
#include <stdint.h>

#define MEMORY_RANGE(name, low, high) uint8_t name [(high) - (low) + 1];
#define MEMORY_ADDR(name, addr) uint8_t name;

/*
 *  	$FFFF 	Interrupt Enable Flag
 * $FF80-$FFFE 	Zero Page - 127 bytes
 * $FF00-$FF7F 	Hardware I/O Registers
 * $FEA0-$FEFF 	Unusable Memory
 * $FE00-$FE9F 	OAM - Object Attribute Memory
 * $E000-$FDFF 	Echo RAM - Reserved, Do Not Use
 * $D000-$DFFF 	Internal RAM - Bank 1-7 (switchable - CGB only)
 * $C000-$CFFF 	Internal RAM - Bank 0 (fixed)
 * $A000-$BFFF 	Cartridge RAM (If Available)
 * $9C00-$9FFF 	BG Map Data 2
 * $9800-$9BFF 	BG Map Data 1
 * $8000-$97FF 	Character RAM
 * $4000-$7FFF 	Cartridge ROM - Switchable Banks 1-xx
 * $0150-$3FFF 	Cartridge ROM - Bank 0 (fixed)
 * $0100-$014F 	Cartridge Header Area
 * $0000-$00FF 	Restart and Interrupt Vectors
 */
struct gb_memory_t {
    union {
        struct {
            MEMORY_RANGE(restart_interrupt_vectors, 0x0000, 0x00FF)
            MEMORY_RANGE(cartridge_header,          0x0100, 0x014F)
            MEMORY_RANGE(cartridge_rom,             0x0150, 0x3FFF)
            MEMORY_RANGE(rom_bank,                  0x4000, 0x7FFF)
            MEMORY_RANGE(character_ram,             0x8000, 0x97FF)
            MEMORY_RANGE(bg_map_data1,              0x9800, 0x9BFF)
            MEMORY_RANGE(bg_map_data2,              0x9C00, 0x9FFF)
            MEMORY_RANGE(cartridge_ram,             0xA000, 0xBFFF)
            MEMORY_RANGE(internal_ram_fixed,        0xC000, 0xCFFF)
            MEMORY_RANGE(internal_ram_switchable,   0xD000, 0xDFFF)
            MEMORY_RANGE(echo,                      0xE000, 0xFDFF)
            MEMORY_RANGE(object_attributes,         0xFE00, 0xFE9F)
            MEMORY_RANGE(unusable,                  0xFEA0, 0xFEFF)
            MEMORY_RANGE(hw_io_registers,           0xFF00, 0xFF7F)
            MEMORY_RANGE(zero_page,                 0xFF80, 0xFFFE)
            MEMORY_ADDR(interrupt_enable_flag,     0xFFFF)
        };

        uint8_t address_space[0x10000];
    };
};

gb_memory_t *gb_memory_new();

#ifdef __cplusplus
};
#endif

#endif //GAMEBOY_MEMORY_H
