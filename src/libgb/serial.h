//
// Created by chris on 7/19/20.
//

#ifndef GAMEBOY_SERIAL_H
#define GAMEBOY_SERIAL_H

#include "gb.h"
#include "io.h"

#ifdef __cplusplus
extern "C" {
#endif

gb_serial_t *gb_serial_new(gb_bus_t *bus, void *ctx,  gb_serial_read_fn_t read,  gb_serial_write_fn_t write);

#ifdef __cplusplus
};
#endif


#endif //GAMEBOY_SERIAL_H
