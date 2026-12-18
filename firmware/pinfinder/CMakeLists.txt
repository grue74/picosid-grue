cmake_minimum_required(VERSION 3.13)

# The PD-SID has an RP2354A (RP2350A with flash inside) and a 12 MHz crystal, like a Pico 2.
set(PICO_BOARD pico2 CACHE STRING "Board type")
if (NOT DEFINED ENV{PICO_SDK_PATH} AND NOT PICO_SDK_PATH)
    set(PICO_SDK_PATH ${CMAKE_CURRENT_LIST_DIR}/../../../pico-sdk)
endif()

include(${CMAKE_CURRENT_LIST_DIR}/pico_sdk_import.cmake)

project(pinfinder C CXX ASM)
pico_sdk_init()

add_executable(pinfinder pinfinder.c)
target_link_libraries(pinfinder pico_stdlib hardware_adc)
pico_enable_stdio_usb(pinfinder 1)
pico_enable_stdio_uart(pinfinder 0)
pico_set_program_name(pinfinder "picosid-grue pinfinder")
pico_add_extra_outputs(pinfinder)
