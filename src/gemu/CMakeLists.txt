FIND_PACKAGE(PkgConfig REQUIRED)
FIND_PACKAGE(Threads REQUIRED)

PKG_CHECK_MODULES(GTK REQUIRED gtk+-3.0)

add_executable(gemu main.c)

target_include_directories(gemu PRIVATE
    ../
    ${GTK_INCLUDE_DIRS}
)

target_link_libraries(gemu gb ${GTK_LIBRARIES} Threads::Threads)