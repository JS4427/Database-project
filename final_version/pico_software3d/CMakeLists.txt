cmake_minimum_required(VERSION 3.13)

include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)

project(pico_storage_3d C CXX ASM)
set(CMAKE_C_STANDARD 11)

pico_sdk_init()

add_executable(pico_storage_3d
    pico_main.c
    render3d.c
    storage_static.c
)

target_link_libraries(pico_storage_3d
    pico_stdlib
    hardware_spi
    hardware_dma
    m
)

pico_enable_stdio_usb(pico_storage_3d 1)
pico_enable_stdio_uart(pico_storage_3d 0)
pico_add_extra_outputs(pico_storage_3d)
