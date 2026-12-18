/*
 * picosid-grue: the fixed-point filter built a second time with the FPU square root
 * (PF_FPU_SQRT), its functions renamed with _fpu, so a benchmark can run both versions.
 * The results must be identical.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#define PF_FPU_SQRT 1
#define pf6581_init pf6581_init_fpu
#define pf6581_write pf6581_write_fpu
#define pf6581_refresh pf6581_refresh_fpu
#define pf6581_clock pf6581_clock_fpu
#define pf6581_clock_avg pf6581_clock_avg_fpu
#define pf6581_clock_sum pf6581_clock_sum_fpu
#define pf6581_set_env_dac pf6581_set_env_dac_fpu
#define pf_isqrt64 pf_isqrt64_fpu
#define pf_spread_index pf_spread_index_fpu
#include "pfilter6581.c"
