cmake_minimum_required(VERSION 3.13)

# The PD-SID: RP2354A (RP2350A with flash inside), 12 MHz crystal, like a Pico 2.
set(PICO_BOARD pico2 CACHE STRING "Board type")
if (NOT DEFINED ENV{PICO_SDK_PATH} AND NOT PICO_SDK_PATH)
    set(PICO_SDK_PATH ${CMAKE_CURRENT_LIST_DIR}/../../../pico-sdk)
endif()
include(${CMAKE_CURRENT_LIST_DIR}/pico_sdk_import.cmake)

project(picosid_bench C CXX ASM)
pico_sdk_init()

include(${CMAKE_CURRENT_LIST_DIR}/../core/sidcore.cmake)
target_link_libraries(sidcore PUBLIC pico_stdlib)
target_compile_options(sidcore PRIVATE -O2)

add_executable(bench bench.cpp)
target_link_libraries(bench sidcore pico_stdlib hardware_clocks hardware_vreg)
target_compile_options(bench PRIVATE -O2)
# everything runs from RAM: per-cycle code must not wait on the flash
pico_set_binary_type(bench copy_to_ram)
pico_enable_stdio_usb(bench 1)
pico_enable_stdio_uart(bench 0)
pico_set_program_name(bench "picosid-grue bench")
pico_add_extra_outputs(bench)

# The fixed-point filter's bench (B4). Its data comes from the host:
#   firmware/host/build/pfexport <dump> <seconds> "<profile>" firmware/bench/gen
set(GEN ${CMAKE_CURRENT_LIST_DIR}/gen)
if (EXISTS ${GEN}/pfparams.c AND EXISTS ${GEN}/benchdump.cpp AND EXISTS ${GEN}/expected.h)
    add_executable(filterbench filterbench.cpp ${GEN}/pfparams.c ${GEN}/benchdump.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../core/pfilter6581.c ${CMAKE_CURRENT_LIST_DIR}/../core/pfilter6581_fpu.c
        ${CMAKE_CURRENT_LIST_DIR}/../core/pvoice.c)
    target_include_directories(filterbench PRIVATE ${CMAKE_CURRENT_LIST_DIR})
    target_link_libraries(filterbench sidcore pico_stdlib hardware_clocks hardware_vreg)
    target_compile_options(filterbench PRIVATE -O2 -fno-math-errno)
    set_source_files_properties(filterbench.cpp PROPERTIES COMPILE_OPTIONS "-O3")
    set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/../core/pfilter6581_fpu.c PROPERTIES
        COMPILE_OPTIONS "-O3;-include;${CMAKE_CURRENT_LIST_DIR}/pf_fast.h")
    set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/../core/pvoice.c PROPERTIES COMPILE_OPTIONS "-O3")
    pico_set_binary_type(filterbench copy_to_ram)
    pico_enable_stdio_usb(filterbench 1)
    pico_enable_stdio_uart(filterbench 0)
    pico_set_program_name(filterbench "picosid-grue filter bench")
    pico_add_extra_outputs(filterbench)
else()
    message(STATUS "filterbench: no generated data in ${GEN} (run pfexport)")
endif()
