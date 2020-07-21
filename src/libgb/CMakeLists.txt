set(SOURCES
    cpu.c
    memory.c
    cartridge.c
    gb.c
    ppu.c
    bus.c serial.c serial.h io.c io.h bits.c bits.h)

add_library(gb ${SOURCES})
target_compile_options(gb PUBLIC -Wall -Werror -ggdb3 -O0 -D_FORTIFY_SOURCE=2 -fstack-clash-protection -fstack-protector-all -fstack-protector-strong -fcf-protection)
target_link_options(gb PUBLIC)