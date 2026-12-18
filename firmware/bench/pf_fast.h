/* picosid-grue bench: the fixed filter's per-cycle functions in scratch X (a 4 KB SRAM bank
 * of its own), so their instruction fetches don't wait on the table reads in main SRAM */
#define PF_FAST __attribute__((section(".scratch_x.pfilter")))
