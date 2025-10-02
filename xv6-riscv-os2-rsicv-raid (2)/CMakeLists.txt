cmake_minimum_required(VERSION 3.10)
project(xv6 C)

set(CMAKE_C_STANDARD 11)

# Collect all .c and .h files so CLion can index them
file(GLOB_RECURSE XV6_SOURCES
        "kernel/*.c"
        "user/*.c"
        "*.h"
)

add_executable(xv6_dummy ${XV6_SOURCES})
