cmake_minimum_required(VERSION 3.16)
project(MiniCache CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()

add_compile_options(-Wall -Wextra -Wpedantic)

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  add_compile_options(-g -fsanitize=address,undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

# The cache code as a library, used by the demo and the tests.
add_library(minicache_core STATIC
  src/CacheConfig.cpp
  src/Cache.cpp
  src/Policies.cpp
  src/Trace.cpp
  src/Simulator.cpp)
target_include_directories(minicache_core PUBLIC include)

# zlib: read gzip-compressed traces (Ubuntu/Debian: sudo apt install zlib1g-dev)
find_package(ZLIB REQUIRED)
target_link_libraries(minicache_core PUBLIC ZLIB::ZLIB)

# Program 1: the demo
add_executable(minicache src/main.cpp)
target_link_libraries(minicache PRIVATE minicache_core)

# Program 2: the tests
add_executable(tests tests/test_cache.cpp)
target_link_libraries(tests PRIVATE minicache_core)



# Program 4: run one trace through many configurations (experiments)
add_executable(sweep src/sweep.cpp)
target_link_libraries(sweep PRIVATE minicache_core)

# Program 5: memory-behaviour features of a trace (input of the ML model)
add_executable(features src/features.cpp)
target_link_libraries(features PRIVATE minicache_core)

# Program 3: the real benchmark (does not use the cache classes)
add_executable(bench src/bench.cpp)
target_compile_options(bench PRIVATE -fno-loop-interchange)

enable_testing()
add_test(NAME cache_tests COMMAND tests)