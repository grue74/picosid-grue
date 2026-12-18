// CPU calibration loops: cycles per iteration of 16 ALU ops, 16 loads, 16 stores, or
// 8 taken branches, with the code in main SRAM, scratch X or flash (XIP).
#pragma once
#include <cstdint>

#define CAL_ALU  "add r0, r0, #1\n add r1, r1, #1\n add r2, r2, #1\n add r3, r3, #1\n" \
                 "add r0, r0, #1\n add r1, r1, #1\n add r2, r2, #1\n add r3, r3, #1\n" \
                 "add r0, r0, #1\n add r1, r1, #1\n add r2, r2, #1\n add r3, r3, #1\n" \
                 "add r0, r0, #1\n add r1, r1, #1\n add r2, r2, #1\n add r3, r3, #1\n"
#define CAL_LD   "ldr r0, [%1]\n ldr r1, [%1, #4]\n ldr r2, [%1, #8]\n ldr r3, [%1, #12]\n" \
                 "ldr r0, [%1, #16]\n ldr r1, [%1, #20]\n ldr r2, [%1, #24]\n ldr r3, [%1, #28]\n" \
                 "ldr r0, [%1]\n ldr r1, [%1, #4]\n ldr r2, [%1, #8]\n ldr r3, [%1, #12]\n" \
                 "ldr r0, [%1, #16]\n ldr r1, [%1, #20]\n ldr r2, [%1, #24]\n ldr r3, [%1, #28]\n"
#define CAL_ST   "str r0, [%1]\n str r1, [%1, #4]\n str r2, [%1, #8]\n str r3, [%1, #12]\n" \
                 "str r0, [%1, #16]\n str r1, [%1, #20]\n str r2, [%1, #24]\n str r3, [%1, #28]\n" \
                 "str r0, [%1]\n str r1, [%1, #4]\n str r2, [%1, #8]\n str r3, [%1, #12]\n" \
                 "str r0, [%1, #16]\n str r1, [%1, #20]\n str r2, [%1, #24]\n str r3, [%1, #28]\n"
#define CAL_BR   "b 1f\n 1: b 2f\n 2: b 3f\n 3: b 4f\n 4: b 5f\n 5: b 6f\n 6: b 7f\n 7: b 8f\n 8:\n"

#define CAL_FN(name, sect, body) \
    __attribute__((noinline, section(sect))) uint32_t name(uint32_t n, uint32_t* mem) \
    { \
        asm volatile("0:\n" body "subs %0, %0, #1\n bne 0b\n" \
                     : "+r"(n) : "r"(mem) : "r0", "r1", "r2", "r3", "memory", "cc"); \
        return n; \
    }
