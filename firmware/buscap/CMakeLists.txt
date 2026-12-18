cmake_minimum_required(VERSION 3.13)

# The PD-SID: RP2354A (RP2350A with flash inside), 12 MHz crystal, like a Pico 2.
set(PICO_BOARD pico2 CACHE STRING "Board type")
if (NOT DEFINED ENV{PICO_SDK_PATH} AND NOT PICO_SDK_PATH)
    set(PICO_SDK_PATH ${CMAKE_CURRENT_LIST_DIR}/../../../pico-sdk)
endif()

include(${CMAKE_CURRENT_LIST_DIR}/pico_sdk_import.cmake)

project(buscap C CXX ASM)
pico_sdk_init()

add_executable(buscap buscap.c)
target_link_libraries(buscap pico_stdlib pico_multicore hardware_pio)
target_compile_options(buscap PRIVATE -O2 -Wall)
# the bus loop must never wait on the flash
pico_set_binary_type(buscap copy_to_ram)
pico_enable_stdio_usb(buscap 1)
pico_enable_stdio_uart(buscap 0)
pico_set_program_name(buscap "picosid-grue buscap")
pico_add_extra_outputs(buscap)
