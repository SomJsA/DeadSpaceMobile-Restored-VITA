cmake_minimum_required(VERSION 3.20)
project(deadespace_mobile_restored_vita_probe C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_executable(dsmr_vita_probe_host vita_main.c)
if(MSVC)
  target_compile_options(dsmr_vita_probe_host PRIVATE /W4)
else()
  target_compile_options(dsmr_vita_probe_host PRIVATE -Wall -Wextra -Wpedantic)
endif()

