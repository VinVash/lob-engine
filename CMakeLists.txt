cmake_minimum_required(VERSION 3.20)
project(lob_engine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(LOB_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(LOB_NATIVE "Use -march=native in Release" ON)
option(LOB_BUILD_TESTS "Build tests" ON)
option(LOB_BUILD_BENCH "Build Google Benchmark micro-benchmarks" ON)

add_compile_options(-Wall -Wextra -Wpedantic)
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")
if(LOB_NATIVE)
  string(APPEND CMAKE_CXX_FLAGS_RELEASE " -march=native")
endif()
if(LOB_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# ---- library ----
add_library(lob src/mapped_file.cpp src/itch_gen.cpp)
target_include_directories(lob PUBLIC include)

# ---- apps ----
add_executable(lob_replay apps/replay/main.cpp)
target_link_libraries(lob_replay PRIVATE lob)
add_executable(lob_gen_itch apps/gen_itch/main.cpp)
target_link_libraries(lob_gen_itch PRIVATE lob)
add_executable(lob_bench apps/bench/main.cpp)
target_link_libraries(lob_bench PRIVATE lob)

include(FetchContent)

if(LOB_BUILD_BENCH)
  set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(benchmark
    URL https://github.com/google/benchmark/archive/refs/tags/v1.9.1.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP ON)
  FetchContent_MakeAvailable(benchmark)
  add_executable(lob_micro apps/bench/micro.cpp)
  target_link_libraries(lob_micro PRIVATE lob benchmark::benchmark)
endif()

if(LOB_BUILD_TESTS)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP ON)
  FetchContent_MakeAvailable(googletest)
  enable_testing()
  add_executable(lob_tests
    tests/test_book.cpp
    tests/test_order_index.cpp
    tests/test_differential.cpp
    tests/test_itch.cpp
    tests/test_golden.cpp)
  target_link_libraries(lob_tests PRIVATE lob GTest::gtest_main)
  target_compile_definitions(lob_tests PRIVATE LOB_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
  include(GoogleTest)
  gtest_discover_tests(lob_tests DISCOVERY_TIMEOUT 60)
endif()
