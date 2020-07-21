//
// Created by chris on 7/15/20.
//

#ifndef GAMEBOY_BUS_H
#define GAMEBOY_BUS_H

#include "gb.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*gb_component_step_fn_t)(void *ctx);

gb_bus_t *gb_bus_new(gb_memory_t *memory);

void gb_bus_step(gb_bus_t *bus);

void gb_bus_run(gb_bus_t *bus);

void gb_bus_write(gb_bus_t *component, uint16_t addr, uint8_t value);

uint8_t gb_bus_read(gb_bus_t *bus, uint16_t addr);

void gb_bus_register_component(
    gb_bus_t *bus,
    void *ctx,
    gb_component_step_fn_t step,
    uint16_t from_addr,
    uint16_t to_addr
);

#ifdef __cplusplus
};
#endif

#endif //GAMEBOY_BUS_H