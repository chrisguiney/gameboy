set(SOURCES
    cpu.c
    memory.c
    cartridge.c
    gb.c
    ppu.c
)

add_library(gb ${SOURCES})
target_compile_options(gb PRIVATE -Wall -Werror -ggdb3 -O0)