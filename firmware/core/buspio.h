/*
 * picosid-grue: the bus sampler's PIO program, packed (see sidpipe.h, PACK_SHIFT).
 *
 * Once per Φ2 cycle, ~410 ns after Φ2 rises (BUSPIO_LATE + 100 PIO cycles at 300 MHz, the
 * synchronizers included), it looks at /CS (the JMP pin). Late, as the SID itself takes the
 * data when Φ2 falls (~500 ns): a C128 at 2 MHz puts it on the bus late, and at ~330 ns the
 * byte before was still there ($D4 of an STA $D4xx: its bits were added to the value).
 * Measured on a PAL C128 (2026-12-30): wrong at ~333 ns, right at ~346-436 ns.
 *
 * - /CS low (a SID access): pushes the pins 0-25 with X in bits 26-31: X counts down from
 *   31 in the idle cycles, so 31 - X idle cycles came before it.
 * - /CS high: counts the cycle in X; on the 32nd idle cycle in a row it pushes the pins with
 *   63 in bits 26-31 (X wrapped below 0) and starts over.
 * So the CPU gets one word per access or per 32 idle cycles, instead of one per cycle.
 *
 * Built at run time with the SDK's encoders (no pioasm); the JMP targets are relative to
 * the program's start (pio_add_program relocates them). Shift right, autopush at 32.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_BUSPIO_H
#define PICOSID_BUSPIO_H

#include <stdint.h>

#include "hardware/pio_instructions.h"

#define BUSPIO_LENGTH 16
#define BUSPIO_LOOP 1           /* the per-cycle loop starts here */
#define BUSPIO_LATE 24          /* extra delay at the edge, PIO cycles (0-31) */

static inline void buspio_build(uint16_t prog[BUSPIO_LENGTH], uint phi2Pin)
{
    const uint idle = 11;
    int i = 0;
    prog[i++] = (uint16_t)pio_encode_set(pio_x, 31);
    /* BUSPIO_LOOP: wait for the rising edge, then ~410 ns into the high phase */
    prog[i++] = (uint16_t)pio_encode_wait_gpio(false, phi2Pin);
    prog[i++] = (uint16_t)(pio_encode_wait_gpio(true, phi2Pin) | pio_encode_delay(BUSPIO_LATE));
    prog[i++] = (uint16_t)(pio_encode_nop() | pio_encode_delay(31));
    prog[i++] = (uint16_t)(pio_encode_nop() | pio_encode_delay(31));
    prog[i++] = (uint16_t)(pio_encode_nop() | pio_encode_delay(31));
    prog[i++] = (uint16_t)pio_encode_jmp_pin(idle);         /* /CS high: idle */
    /* an access: the pins, then the idle count (shifted right: the count ends up on top) */
    prog[i++] = (uint16_t)pio_encode_in(pio_pins, 26);
    prog[i++] = (uint16_t)pio_encode_in(pio_x, 6);
    prog[i++] = (uint16_t)pio_encode_set(pio_x, 31);
    prog[i++] = (uint16_t)pio_encode_jmp(BUSPIO_LOOP);
    /* idle (11): count; the 32nd in a row pushes a word (X is then -1: 63 on top) */
    prog[i++] = (uint16_t)pio_encode_jmp_x_dec(BUSPIO_LOOP);
    prog[i++] = (uint16_t)pio_encode_in(pio_pins, 26);
    prog[i++] = (uint16_t)pio_encode_in(pio_x, 6);
    prog[i++] = (uint16_t)pio_encode_set(pio_x, 31);
    prog[i++] = (uint16_t)pio_encode_jmp(BUSPIO_LOOP);
}

#endif
