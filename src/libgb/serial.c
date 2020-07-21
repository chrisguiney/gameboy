//
// Created by chris on 7/19/20.
//

#include "serial.h"
#include "bus.h"
#include "bits.h"
#include "io.h"

#include <stdlib.h>

struct gb_serial_t {
    gb_bus_t *bus;

    void  *ctx;
    gb_serial_read_fn_t read;
    gb_serial_write_fn_t write;
};

static void gb_serial_step(gb_serial_t *serial)
{
    uint8_t sct = gb_bus_read(serial->bus, 0xFF02);
    if(gb_bit_isset(sct, 7))
    {
        /*
         * Transfer has been requested
         */
        serial->write(serial->ctx,  gb_bus_read(serial->bus, 0xFF01));

        /*
         * acknowledge the read
         * TODO this should put the serial port into a read only state for 8 cycles, so it can transfer
         * one bit/cycle, and read in one bit/cycle
         *
         * for now this is really only being used for capturing the output of tests, so not too pressing.
         */
        gb_bus_write(serial->bus, 0xFF02, 0);
    }
}

static void gb_serial_bus_step(void *serial)
{
    gb_serial_step(serial);
}

gb_serial_t *gb_serial_new(gb_bus_t *bus, void *ctx, gb_serial_read_fn_t read,  gb_serial_write_fn_t write)
{
    gb_serial_t *serial = calloc(1, sizeof *serial);
    serial->bus = bus;
    serial->ctx = ctx;
    serial->read = read;
    serial->write = write;

    gb_bus_register_component(bus, serial, gb_serial_bus_step, 0xFF01, 0xFF03);

    return serial;
}