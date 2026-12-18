/* picosid firmware: only the integer hand-off's filter step (the one core 1 runs) goes to
 * scratch X, core 1's own 4 KB bank; the other step functions are dropped by the linker */
#define PF_FAST
#define PF_FAST_SUM __attribute__((section(".scratch_x.pfilter")))
