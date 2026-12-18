# Standalone tests for the websocket auth policy and the remote input parser.
#   cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests
# Add -DIO_TESTS_ASAN=ON to build with AddressSanitizer.
cmake_minimum_required(VERSION 3.16)
project(io_security_tests CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(IO_TESTS_ASAN "Build with AddressSanitizer" OFF)

add_executable(security_tests security_tests.cpp)
target_include_directories(
  security_tests PRIVATE ../deps/common ../deps/libuiohook/include ../deps/sdl3/include)
# The tests only use SDL's types and constants, so don't let SDL take over main()
target_compile_definitions(security_tests PRIVATE SDL_MAIN_HANDLED)

if(IO_TESTS_ASAN)
  if(MSVC)
    target_compile_options(security_tests PRIVATE /fsanitize=address /Zi)
    target_link_options(security_tests PRIVATE /INCREMENTAL:NO)
  else()
    target_compile_options(security_tests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(security_tests PRIVATE -fsanitize=address,undefined)
  endif()
endif()

enable_testing()
add_test(NAME security_tests COMMAND security_tests)
