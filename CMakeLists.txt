cmake_minimum_required(VERSION 3.16)
project(gameboy)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)



enable_testing()


add_subdirectory(src)
add_subdirectory(test)

file(COPY share DESTINATION ${CMAKE_BINARY_DIR})