# Host build: renders the SID core to WAV files, for listening before flashing.
cmake_minimum_required(VERSION 3.13)
project(picosid_host C CXX)
include(${CMAKE_CURRENT_LIST_DIR}/../core/sidcore.cmake)
add_executable(render render.cpp)
target_include_directories(render PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(render sidcore)
if (MINGW)
    target_link_options(render PRIVATE -static)
endif()

# The reference: the full residfp-grue model (filter, chip profiles, resampler).
file(GLOB RESIDFP_ALL_SOURCES ${RESIDFP_DIR}/src/*.cpp)
add_executable(refrender refrender.cpp fixedfilter.cpp ${CMAKE_CURRENT_LIST_DIR}/../core/pfilter6581.c ${CMAKE_CURRENT_LIST_DIR}/../core/pfilter8580.c ${RESIDFP_ALL_SOURCES} ${RESIDFP_DIR}/src/resample/SincResampler.cpp)
target_include_directories(refrender PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../core
    ${CMAKE_BINARY_DIR}/sidcore_gen ${RESIDFP_DIR}/src)
target_compile_features(refrender PRIVATE cxx_std_17)
if (MINGW)
    target_link_options(refrender PRIVATE -static)
endif()

# The filter benchmark's data for the board (parameters, a dump, the expected hashes).
add_executable(pfexport pfexport.cpp fixedfilter.cpp ${CMAKE_CURRENT_LIST_DIR}/../core/pfilter6581.c ${CMAKE_CURRENT_LIST_DIR}/../core/pfilter8580.c
    ${CMAKE_CURRENT_LIST_DIR}/../core/pfilter6581_fpu.c ${RESIDFP_ALL_SOURCES}
    ${RESIDFP_DIR}/src/resample/SincResampler.cpp)
target_include_directories(pfexport PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../core
    ${CMAKE_BINARY_DIR}/sidcore_gen ${RESIDFP_DIR}/src)
target_link_libraries(pfexport sidcore)
target_compile_features(pfexport PRIVATE cxx_std_17)
if (MINGW)
    target_link_options(pfexport PRIVATE -static)
endif()

# The flat C voices (core/pvoice.c) against residfp's, every cycle: dumps and fuzzing.
# the configuration protocol and the settings log
add_executable(fwcheck fwcheck.cpp ${CMAKE_CURRENT_LIST_DIR}/../core/fwupdate.c
    ${CMAKE_CURRENT_LIST_DIR}/../core/fwrecv.c ${CMAKE_CURRENT_LIST_DIR}/../core/tinfl.c
    ${CMAKE_CURRENT_LIST_DIR}/../core/sidconfig.c)
target_include_directories(fwcheck PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../core)
target_compile_options(fwcheck PRIVATE -O2 -Wall)
if (MINGW)
    target_link_options(fwcheck PRIVATE -static)
endif()

add_executable(configcheck configcheck.cpp ${CMAKE_CURRENT_LIST_DIR}/../core/sidconfig.c
    ${CMAKE_CURRENT_LIST_DIR}/../core/settingslog.c)
target_include_directories(configcheck PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../core)
target_compile_options(configcheck PRIVATE -O2 -Wall)
if (MINGW)
    target_link_options(configcheck PRIVATE -static)
endif()

# the firmware's bus PIO program, built with the SDK's encoders, for piosim.py
# (the Pico SDK: PICO_SDK_PATH, or a pico-sdk directory next to this project)
if (DEFINED ENV{PICO_SDK_PATH})
    set(SDK_DIR $ENV{PICO_SDK_PATH})
else()
    set(SDK_DIR ${CMAKE_CURRENT_LIST_DIR}/../../../pico-sdk)
endif()
add_executable(piodump piodump.c)
target_include_directories(piodump PRIVATE ${CMAKE_CURRENT_LIST_DIR}/picostub
    ${CMAKE_CURRENT_LIST_DIR}/../core
    ${SDK_DIR}/src/rp2_common/hardware_pio/include)

# core 0's pipeline as the firmware runs it, against the filter bench (needs picosid/gen)
set(PICOSID_GEN ${CMAKE_CURRENT_LIST_DIR}/../picosid/gen)
if (EXISTS ${PICOSID_GEN}/pfparams.c)
    add_executable(pipecheck pipecheck.cpp ${PICOSID_GEN}/pfparams.c ${PICOSID_GEN}/benchdump.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../core/pvoice.c ${CMAKE_CURRENT_LIST_DIR}/../core/pfilter6581_fpu.c
        ${CMAKE_CURRENT_LIST_DIR}/../core/pfilter8580.c)
    target_include_directories(pipecheck PRIVATE ${PICOSID_GEN} ${CMAKE_CURRENT_LIST_DIR}/../core)
    target_link_libraries(pipecheck sidcore)
    target_compile_options(pipecheck PRIVATE -O2 -ffp-contract=off)
    if (MINGW)
        target_link_options(pipecheck PRIVATE -static)
    endif()
endif()

add_executable(pvcheck pvcheck.cpp ${CMAKE_CURRENT_LIST_DIR}/../core/pvoice.c)
target_link_libraries(pvcheck sidcore)
target_compile_options(pvcheck PRIVATE -O2)
# per-voice counters of the exact paths, and pvcheck -b's per-window report (host only)
target_compile_definitions(pvcheck PRIVATE PV_PROFILE)
if (MINGW)
    target_link_options(pvcheck PRIVATE -static)
endif()

add_executable(fakecheck fakecheck.cpp ${CMAKE_CURRENT_LIST_DIR}/../core/pvoice.c)
target_include_directories(fakecheck PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../core)
target_link_libraries(fakecheck sidcore)
target_compile_options(fakecheck PRIVATE -O2)
if (MINGW)
    target_link_options(fakecheck PRIVATE -static)
endif()

add_executable(regcheck regcheck.cpp)
target_link_libraries(regcheck sidcore)
target_compile_options(regcheck PRIVATE -O2)
if (MINGW)
    target_link_options(regcheck PRIVATE -static)
endif()

# The 8580 profiles' blocks from the full model, for pfcompare.py --8580 against pfbuild -8.
add_executable(pfref8580 pfref8580.cpp ${CMAKE_CURRENT_LIST_DIR}/../core/pfilter8580.c ${RESIDFP_ALL_SOURCES} ${RESIDFP_DIR}/src/resample/SincResampler.cpp)
target_include_directories(pfref8580 PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../core
    ${CMAKE_BINARY_DIR}/sidcore_gen ${RESIDFP_DIR}/src)
target_compile_features(pfref8580 PRIVATE cxx_std_17)
if (MINGW)
    target_link_options(pfref8580 PRIVATE -static)
endif()

# The chip profiles built as the board builds them (RESIDFP_SAMPLED), for pfcompare.py.
add_executable(pfbuild pfbuild.cpp ${CMAKE_CURRENT_LIST_DIR}/../core/pfprofile.cpp ${RESIDFP_ALL_SOURCES} ${RESIDFP_DIR}/src/resample/SincResampler.cpp)
target_include_directories(pfbuild PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../core
    ${CMAKE_BINARY_DIR}/sidcore_gen ${RESIDFP_DIR}/src)
target_compile_definitions(pfbuild PRIVATE RESIDFP_SAMPLED)
target_compile_features(pfbuild PRIVATE cxx_std_17)
target_compile_options(pfbuild PRIVATE -O2)
if (MINGW)
    target_link_options(pfbuild PRIVATE -static)
endif()
