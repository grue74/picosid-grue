# The SID core (firmware/core) with residfp's voice classes, for any target.
# residfp is the project's own copy of residfp-grue (residfp/, see README.picosid.md).

set(RESIDFP_DIR ${CMAKE_CURRENT_LIST_DIR}/../../residfp)
if (NOT EXISTS ${RESIDFP_DIR}/src/WaveformGenerator.cpp)
    message(FATAL_ERROR "residfp not found at ${RESIDFP_DIR}")
endif()

# siddefs-fp.h, generated from residfp's template (normally done by its configure)
set(RESIDFP_BRANCH_HINTS 1)
set(HAVE_BUILTIN_EXPECT 1)
set(RESIDFP_INLINING 1)
set(RESIDFP_INLINE inline)
set(PACKAGE_VERSION "residfp-grue")
configure_file(${RESIDFP_DIR}/src/siddefs-fp.h.in ${CMAKE_BINARY_DIR}/sidcore_gen/siddefs-fp.h @ONLY)

add_library(sidcore STATIC
    ${CMAKE_CURRENT_LIST_DIR}/sidcore.cpp
    ${RESIDFP_DIR}/src/WaveformGenerator.cpp
    ${RESIDFP_DIR}/src/EnvelopeGenerator.cpp
    ${RESIDFP_DIR}/src/WaveformCalculator.cpp
    ${RESIDFP_DIR}/src/Dac.cpp
)
target_include_directories(sidcore PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_BINARY_DIR}/sidcore_gen
    ${RESIDFP_DIR}/src
)
target_compile_features(sidcore PUBLIC cxx_std_17)
# no threads on bare metal: WaveformCalculator's cache lock becomes a no-op
target_compile_options(sidcore PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-include ${CMAKE_CURRENT_LIST_DIR}/mutex_shim.h>)
# no fused multiply-add: the voices' float math must round the same on the board (M33 has
# VFMA) and the host, so the filter benchmark's inputs can be compared bit for bit
target_compile_options(sidcore PUBLIC -ffp-contract=off)
