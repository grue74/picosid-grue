/* picosid-grue host: just enough of pico.h for the SDK's hardware/pio_instructions.h, so the
 * firmware's PIO programs can be built and checked on the PC (piodump, piosim.py) */
#ifndef PICOSID_HOST_PICO_STUB_H
#define PICOSID_HOST_PICO_STUB_H
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
typedef unsigned int uint;
#define valid_params_if(x, test) ((void)0)
#define PARAM_ASSERTIONS_ENABLED(x) 0
#ifndef PICO_PIO_VERSION
#define PICO_PIO_VERSION 1
#endif
#endif
