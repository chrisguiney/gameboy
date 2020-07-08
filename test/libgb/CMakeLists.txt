find_package(GTest REQUIRED)

add_executable(
        libgb_test

        cpu_test.cpp
        gb_test.cpp)

target_include_directories(libgb_test PRIVATE ${GTEST_INCLUDE_DIRS} ../../src)

target_link_libraries(libgb_test GTest::Main libgb)

add_test(libgb_tests libgb_test)