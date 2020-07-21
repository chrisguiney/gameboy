//
// Created by chris on 7/19/20.
//

#ifndef GAMEBOY_IO_H
#define GAMEBOY_IO_H

#include <stdint.h>

typedef enum gb_io_op_t {
    GB_BUS_OP_READ,
    GB_BUS_OP_WRITE
} gb_io_op_t;

typedef struct gb_io_t {
    gb_io_op_t op;
    uint16_t   addr;
    uint8_t    value;
} gb_io_t;

typedef void (*gb_io_callback_t)(void *ctx, gb_io_t* io);

#endif //GAMEBOY_IO_H
