cmake_minimum_required(VERSION 3.13)

# The PD-SID: RP2354A (RP2350A with flash inside), 12 MHz crystal, like a Pico 2.
set(PICO_BOARD pico2 CACHE STRING "Board type")
if (NOT DEFINED ENV{PICO_SDK_PATH} AND NOT PICO_SDK_PATH)
    set(PICO_SDK_PATH ${CMAKE_CURRENT_LIST_DIR}/../../../pico-sdk)
endif()
include(${CMAKE_CURRENT_LIST_DIR}/pico_sdk_import.cmake)

project(picosid C CXX ASM)
pico_sdk_init()

set(CORE ${CMAKE_CURRENT_LIST_DIR}/../core)
include(${CORE}/sidcore.cmake)
target_link_libraries(sidcore PUBLIC pico_stdlib)
target_compile_options(sidcore PRIVATE -O2)

# The profile's parameters, a test dump and its expected hashes come from the host
# (then pipecheck, run in gen/, writes gen/pipe_expected.h; and the 8580 profiles' expected
# self-test hashes, gen/pipe8580_expected.h, in gen/ too):
#   firmware/host/build/pfexport <dump> <seconds> "<profile>" firmware/picosid/gen 3
#   firmware/host/build/pfbuild -8 <dir> 4
#   firmware/host/build/pipecheck --8580 <dir>
set(GEN ${CMAKE_CURRENT_LIST_DIR}/gen)
if (NOT EXISTS ${GEN}/pfparams.c)
    message(FATAL_ERROR "picosid: no generated data in ${GEN} (run pfexport)")
endif()
if (NOT EXISTS ${GEN}/pipe8580_expected.h)
    message(FATAL_ERROR "picosid: no ${GEN}/pipe8580_expected.h (pfbuild -8, then pipecheck --8580)")
endif()

# The chip profile builder: the rest of residfp, RESIDFP_SAMPLED (core/pfprofile.h). It
# runs from flash (ld/section_copy_to_ram_rodata.incl).
set(RESIDFP_SRC ${CMAKE_CURRENT_LIST_DIR}/../../residfp/src)
file(GLOB RESIDFP_RESAMPLE ${RESIDFP_SRC}/resample/*.cpp)
add_library(pfbuild STATIC ${CORE}/pfprofile.cpp
    ${RESIDFP_SRC}/ChipProfiles.cpp ${RESIDFP_SRC}/ExternalFilter.cpp ${RESIDFP_SRC}/Filter.cpp
    ${RESIDFP_SRC}/Filter6581.cpp ${RESIDFP_SRC}/Filter8580.cpp ${RESIDFP_SRC}/FilterModelConfig.cpp
    ${RESIDFP_SRC}/FilterModelConfig6581.cpp ${RESIDFP_SRC}/FilterModelConfig8580.cpp
    ${RESIDFP_SRC}/Integrator6581.cpp ${RESIDFP_SRC}/Integrator8580.cpp ${RESIDFP_SRC}/OpAmp.cpp
    ${RESIDFP_SRC}/SID.cpp ${RESIDFP_SRC}/Spline.cpp ${RESIDFP_SRC}/State.cpp ${RESIDFP_RESAMPLE})
target_compile_definitions(pfbuild PRIVATE RESIDFP_SAMPLED)
target_link_libraries(pfbuild PUBLIC sidcore)
target_compile_options(pfbuild PRIVATE -O2
    $<$<COMPILE_LANGUAGE:CXX>:-include ${CORE}/mutex_shim.h>)

# The players' build (the update image, docs/firmware-update.md): no PC reference profile
# and no self-test data, ~170 KB instead of 450.
option(PICOSID_LEAN "The players' build: no self-test, no PC reference profile" OFF)
if (PICOSID_LEAN)
    set(PICOSID_GEN_SOURCES)
else()
    # PICOSID_BENCH_DUMP: another dump for the self-test ('t'), a benchdump.cpp in pfexport's
    # format: for timing core 0 on a tune (the hashes then DIFFER; the speed line counts)
    set(PICOSID_BENCH_DUMP "" CACHE FILEPATH "The self-test's dump (default: gen/benchdump.cpp)")
    if (PICOSID_BENCH_DUMP)
        set(PICOSID_GEN_SOURCES ${GEN}/pfparams.c ${PICOSID_BENCH_DUMP})
    else()
        set(PICOSID_GEN_SOURCES ${GEN}/pfparams.c ${GEN}/benchdump.cpp)
    endif()
endif()
# The firmware update's worker and its inflater (core/fwupdate.h): core 1 runs them only in
# update mode, between flash operations, so they stay in flash (ld/section_copy_to_ram_rodata.incl)
add_library(fwupdate STATIC ${CORE}/fwupdate.c ${CORE}/tinfl.c)
target_include_directories(fwupdate PUBLIC ${CORE})
target_compile_options(fwupdate PRIVATE -O2)

add_executable(picosid picosid.cpp ${PICOSID_GEN_SOURCES} ${CORE}/fwrecv.c
    ${CORE}/pvoice.c ${CORE}/pfilter6581_fpu.c ${CORE}/pfilter8580.c ${CORE}/sidconfig.c
    ${CORE}/settingslog.c)
target_include_directories(picosid PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(picosid fwupdate pfbuild sidcore pico_stdlib pico_multicore hardware_pio hardware_pwm hardware_dma
    hardware_clocks hardware_vreg hardware_watchdog hardware_flash hardware_adc)
target_compile_options(picosid PRIVATE -O2 -fno-math-errno)
# development: extra defines for the firmware's own sources (e.g. "PV_SHIFT3=0", A/B timing)
set(PICOSID_EXTRA_DEFS "" CACHE STRING "Extra compile definitions (development)")
if (PICOSID_EXTRA_DEFS)
    target_compile_definitions(picosid PRIVATE ${PICOSID_EXTRA_DEFS})
endif()
# no default core 1 stack in scratch X (the filter's code is there; ours is in main RAM)
target_compile_definitions(picosid PRIVATE PICO_CORE1_STACK_SIZE=0)
# USB is core 1's: the SDK's background task runs from a timer interrupt on core 0, whose
# interrupts are off in the bus loop (the board then never enumerates). Core 1 calls
# tud_task() itself.
target_compile_definitions(picosid PRIVATE PICO_STDIO_USB_ENABLE_IRQ_BACKGROUND_TASK=0
    PICO_MALLOC_PANIC=0     # the logs' mallocs check for NULL: no panic when the heap is short
    CFG_TUD_CDC_TX_BUFSIZE=1024)    # the console: fewer, bigger USB writes (was 64)
# Development: reboot into BOOTSEL if USB isn't mounted 20 s after boot, or if the watchdog
# fires (either core stuck for 2 s), so a broken firmware can be replaced without the BOOT
# button. Turn off for a C64 without USB connected.
# The profile in use built on the board (core/pfprofile.h). OFF: the PC's reference
# profile only (gen/pfparams.c), no switching: the fallback if the board's build misbehaves.
option(PICOSID_BUILD_PROFILES "Build the chip profile in use on the board" ON)
target_compile_definitions(picosid PRIVATE PICOSID_BUILD_PROFILES=$<BOOL:${PICOSID_BUILD_PROFILES}>
    PICOSID_LEAN=$<BOOL:${PICOSID_LEAN}>)
option(PICOSID_BOOTSEL_FALLBACK "Reboot into BOOTSEL if USB isn't mounted in 20 s" ON)
if (PICOSID_BOOTSEL_FALLBACK)
    target_compile_definitions(picosid PRIVATE PICOSID_BOOTSEL_FALLBACK=1)
endif()
set_source_files_properties(${CORE}/pvoice.c PROPERTIES COMPILE_OPTIONS "-O3")
# the filter's per-step code in scratch X (core 1's own bank)
set_source_files_properties(${CORE}/pfilter6581_fpu.c ${CORE}/pfilter8580.c PROPERTIES
    COMPILE_OPTIONS "-O3;-include;${CMAKE_CURRENT_LIST_DIR}/pf_fast.h")
# everything runs from RAM: the per-cycle code must not wait on the flash
pico_set_binary_type(picosid copy_to_ram)
pico_add_linker_script_override_path(picosid ${CMAKE_CURRENT_LIST_DIR}/ld GLOB_FILES)
# the DMA rings (bus 4 KB, audio 8 KB, each aligned to its size) at the top of RAM, the
# heap below them (picosid.cpp: busRing, audioRing)
set(PICOSID_RING_BASE 0x2007D000)
target_compile_definitions(picosid PRIVATE PICOSID_RING_BASE=${PICOSID_RING_BASE})
target_link_options(picosid PRIVATE -Wl,--defsym=HEAP_LIMIT=${PICOSID_RING_BASE})
pico_enable_stdio_usb(picosid 1)
# core 1 calls tud_task() itself; the SDK's background task would run on core 0's timer
target_compile_definitions(picosid PRIVATE PICO_STDIO_USB_ENABLE_IRQ_BACKGROUND_TASK=0)
pico_enable_stdio_uart(picosid 0)
pico_set_program_name(picosid "picosid-grue")
pico_add_extra_outputs(picosid)

if (CMAKE_CXX_FLAGS_RELEASE MATCHES "PICOSID_HEAP_TRACE")
    target_compile_definitions(picosid PRIVATE PICO_PANIC_FUNCTION=tracePanic)
endif()
