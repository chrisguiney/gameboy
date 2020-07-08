//
// Created by chris on 6/25/20.
//

#include "memory.h"

gb_memory_t *gb_memory_new()
{
    return calloc(1, sizeof(gb_memory_t));
}