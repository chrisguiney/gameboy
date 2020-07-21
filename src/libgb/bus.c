//
// Created by chris on 7/15/20.
//


#include "bus.h"
#include "memory.h"
#include "gb.h"
#include "io.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <pthread.h>


typedef struct gb_component_t
{
    uint64_t       id;           /* id of component */

    void *ctx;
    gb_component_step_fn_t step;

    struct {
        uint16_t from;
        uint16_t to;
    } address_range; /* address range accessible by this component */
} gb_component_t;

struct gb_bus_t
{
    gb_component_t  **components;    /* array of components */
    size_t           components_len; /* number of components installed */
    size_t           components_cap; /* number of components allocated */

    gb_memory_t *memory;             /* memory attached to the bus */
};

static void gb_component_step(gb_component_t *component)
{
    component->step(component->ctx);
}

static void gb_components_realloc(gb_bus_t *bus, size_t cap)
{
    gb_component_t **components = calloc(cap, sizeof(gb_component_t*));
    if(!components)
    {
        abort(); /* out of memory, or worse */
    }

    if(bus->components != NULL) /* no need to copy/free on first allocation */
    {
        memmove(components, bus->components, bus->components_len);
        free(bus->components);
    }

    bus->components = components;
    bus->components_cap = cap;
}

static void gb_io_do_read(gb_bus_t *bus, gb_io_t *read)
{
    read->value = bus->memory->address_space[read->addr];
}

static void gb_io_do_write(gb_bus_t *bus, const gb_io_t* write)
{
    bus->memory->address_space[write->addr] = write->value;
}

/*
 * gb_bus_step either executes the next component, or completes a bus i/o operation
 */
void gb_bus_step(gb_bus_t *bus)
{
    for(int i = 0; i < bus->components_len; i++)
    {
        gb_component_step(bus->components[i]);
    }
}

gb_bus_t *gb_bus_new(gb_memory_t *memory)
{
    gb_bus_t *bus = calloc(1, sizeof *bus);
    if(bus == NULL)
    {
        abort();
    }

    bus->memory = memory;

    gb_components_realloc(bus, 12 /* decent starting point */);

    return bus;
}

void gb_bus_register_component(gb_bus_t *bus, void *ctx, gb_component_step_fn_t step, uint16_t from_addr, uint16_t to_addr)
{
    if(bus->components_len >= (bus->components_cap - 1))
    {
        gb_components_realloc(bus, bus->components_cap * 2);
    }

    uint64_t id = bus->components_len++;
    gb_component_t *component = calloc(1, sizeof *component);

    component->id = id;
    component->ctx = ctx;
    component->step = step;
    component->address_range.from = from_addr;
    component->address_range.to = to_addr;


    bus->components[component->id] = component;

}

void gb_bus_write(gb_bus_t *bus, uint16_t addr, uint8_t value)
{

    gb_io_t io = {
        .op        = GB_BUS_OP_WRITE,
        .addr      = addr,
        .value     = value
    };

    gb_io_do_write(bus, &io);
}

uint8_t gb_bus_read(gb_bus_t *bus, uint16_t addr)
{
   gb_io_t io = {
        .op        = GB_BUS_OP_READ,
        .addr      = addr,
    };

   gb_io_do_read(bus, &io);
   return io.value;
}