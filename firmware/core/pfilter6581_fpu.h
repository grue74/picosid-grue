/*
 * picosid-grue: the fixed-point filter with the FPU square root (see pfilter6581_fpu.c).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_PFILTER6581_FPU_H
#define PICOSID_PFILTER6581_FPU_H

#include "pfilter6581.h"

#ifdef __cplusplus
extern "C" {
#endif

void pf6581_init_fpu(pf6581 *f, const pf6581_params *p);
void pf6581_write_fpu(pf6581 *f, int reg, uint8_t value);
void pf6581_refresh_fpu(pf6581 *f);
uint16_t pf6581_clock_fpu(pf6581 *f, const int32_t v[3], const uint8_t env[3]);
uint16_t pf6581_clock_avg_fpu(pf6581 *f, const int32_t vsum[3], const uint8_t env[3]);
void pf6581_set_env_dac_fpu(pf6581 *f, const float envDAC[256]);
uint16_t pf6581_clock_sum_fpu(pf6581 *f, const int32_t wsum[3], const uint8_t env[3]);
uint32_t pf_isqrt64_fpu(uint64_t x);
int32_t pf_spread_index_fpu(const int32_t *in, int n, int32_t sum, int32_t strength, int32_t vddt);

#ifdef __cplusplus
}
#endif

#endif
