find_package(GTest REQUIRED)

add_executable(
        gb_test

        cpu_test.cpp
        gb_test.cpp)

target_include_directories(gb_test PRIVATE ${GTEST_INCLUDE_DIRS} ../../src)

target_link_libraries(gb_test GTest::Main gb)

add_test(gb_tests gb_test)