set(
        SOURCES
        cpu.c
        memory.c
        cartridge.c cartridge.h gb.c gb.h)

add_library(libgb ${SOURCES})
target_compile_options(libgb PRIVATE -Wall -Werror -ggdb3 -O0)