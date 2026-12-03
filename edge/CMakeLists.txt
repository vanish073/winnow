cmake_minimum_required(VERSION 3.25)
project(winnow_edge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(WINNOW_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(WINNOW_BUILD_TESTS "Build unit tests" ON)

add_library(winnow_warnings INTERFACE)
target_compile_options(winnow_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror)
if(WINNOW_SANITIZE)
  target_compile_options(winnow_warnings INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(winnow_warnings INTERFACE -fsanitize=address,undefined)
endif()

configure_file(include/winnow/version.hpp.in ${CMAKE_BINARY_DIR}/generated/winnow/version.hpp @ONLY)

add_library(winnow_core src/version.cpp)
target_include_directories(winnow_core PUBLIC include ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(winnow_core PRIVATE winnow_warnings)

add_executable(winnow_edge apps/winnow_edge.cpp)
target_link_libraries(winnow_edge PRIVATE winnow_core winnow_warnings)

if(WINNOW_BUILD_TESTS)
  include(FetchContent)
  FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.18.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)
  enable_testing()
  add_executable(winnow_tests tests/test_version.cpp)
  target_link_libraries(winnow_tests PRIVATE winnow_core winnow_warnings GTest::gtest_main)
  include(GoogleTest)
  gtest_discover_tests(winnow_tests)
endif()
