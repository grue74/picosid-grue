/*
 * picosid-grue: the read path's PIO program. It answers the C64's reads of the SID without
 * the CPU: on a read it pushes the address of the register's entry in a table of 32 byte
 * pointers (aligned to 128). One DMA channel copies that entry's address into a second
 * channel's read address; the second copies the entry (where the register's byte is) into a
 * third channel's read address; the third copies the byte into the TX FIFO. The program
 * drives it on D0-D7 until just after Φ2 falls. (The table points $19-$1C into the register
 * file, the rest at the bus value, which the write watcher keeps without the CPU.)
 *
 *   start:  pull block              the table's address >> 7, once
 *           mov y, osr
 *   loop:   wait 0 gpio Φ2
 *           wait 1 gpio Φ2
 *           nop [30]                ~110 ns into Φ2 high (300 MHz): address, R/W and /CS settled
 *           jmp pin read            the JMP pin is R/W (high: a read)
 *           jmp loop
 *   read:   mov osr, pins           all pins (in_base 0)
 *           out null, 13            D0-D7 and the unused 8-12
 *           out x, 1                /CS
 *           jmp x-- loop            high: not the SID
 *           out null, 7             GPIO 14-20
 *           mov isr, y
 *           in osr, 5               A0-A4
 *           in null, 2              ISR = table address | register x 4 (shift left)
 *           push block
 *           pull block              the byte (DMA)
 *           out pins, 8
 *           mov pindirs, ~null      D0-D7 out (out_base 0, out_count 8)
 *           wait 0 gpio Φ2
 *           nop [17]                hold ~60 ns into Φ1
 *           mov pindirs, null
 *           jmp loop
 *
 * Built at run time with the SDK's encoders, like core/buspio.h; the JMP targets are relative
 * to the program's start. In shift left, out shift right, no autopush or autopull.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_READPIO_H
#define PICOSID_READPIO_H

#include <stdint.h>

#include "hardware/pio_instructions.h"

#define READPIO_LENGTH 23

static inline void readpio_build(uint16_t prog[READPIO_LENGTH], uint phi2Pin)
{
    const uint loop = 2, read = 7;
    int i = 0;
    prog[i++] = (uint16_t)pio_encode_pull(false, true);
    prog[i++] = (uint16_t)pio_encode_mov(pio_y, pio_osr);
    /* loop (2) */
    prog[i++] = (uint16_t)pio_encode_wait_gpio(false, phi2Pin);
    prog[i++] = (uint16_t)pio_encode_wait_gpio(true, phi2Pin);
    prog[i++] = (uint16_t)(pio_encode_nop() | pio_encode_delay(30));
    prog[i++] = (uint16_t)pio_encode_jmp_pin(read);
    prog[i++] = (uint16_t)pio_encode_jmp(loop);
    /* read (7) */
    prog[i++] = (uint16_t)pio_encode_mov(pio_osr, pio_pins);
    prog[i++] = (uint16_t)pio_encode_out(pio_null, 13);
    prog[i++] = (uint16_t)pio_encode_out(pio_x, 1);
    prog[i++] = (uint16_t)pio_encode_jmp_x_dec(loop);
    prog[i++] = (uint16_t)pio_encode_out(pio_null, 7);
    prog[i++] = (uint16_t)pio_encode_mov(pio_isr, pio_y);
    prog[i++] = (uint16_t)pio_encode_in(pio_osr, 5);
    prog[i++] = (uint16_t)pio_encode_in(pio_null, 2);
    prog[i++] = (uint16_t)pio_encode_push(false, true);
    prog[i++] = (uint16_t)pio_encode_pull(false, true);
    prog[i++] = (uint16_t)pio_encode_out(pio_pins, 8);
    prog[i++] = (uint16_t)pio_encode_mov_not(pio_pindirs_mov, pio_null);
    prog[i++] = (uint16_t)pio_encode_wait_gpio(false, phi2Pin);
    prog[i++] = (uint16_t)(pio_encode_nop() | pio_encode_delay(17));
    prog[i++] = (uint16_t)pio_encode_mov(pio_pindirs_mov, pio_null);
    prog[i++] = (uint16_t)pio_encode_jmp(loop);
}

/*
 * The write watcher (its own PIO block): on a write to the SID it pushes the register and the
 * data byte (bits 8-12, 0-7: A0-A4 are GPIO 21-25); a DMA channel stores the byte as the bus value (8-bit reads of
 * the FIFO: the bottom byte), ~0.45 us after Φ2 rose (core 0 is up to ~30 us behind the bus,
 * and a program may read the bus value a few cycles after a write). A second SM with the
 * same program feeds core 1's fake OSC3 (core/fake3.h).
 *
 *   loop:   wait 0 gpio Φ2
 *           wait 1 gpio Φ2 [17]
 *           nop [31], nop [31], nop [31]   the data is read ~410 ns after the edge at 300 MHz
 *                                          (as the sampler: why so late, see buspio.h)
 *           jmp pin loop            the JMP pin is R/W: a read isn't ours
 *           mov osr, pins
 *           out null, 13
 *           out x, 1                /CS
 *           jmp x-- loop
 *           out null, 7             GPIO 14-20
 *           in osr, 5               A0-A4 (GPIO 21-25)
 *           in pins, 8              D0-D7 (in shift left: the byte at the bottom)
 *           push noblock
 */

#define WRITEPIO_LENGTH 14
#define WRITEPIO_LATE 17        /* extra delay at the edge, PIO cycles (0-31) */

static inline void writepio_build(uint16_t prog[WRITEPIO_LENGTH], uint phi2Pin)
{
    const uint loop = 0;
    int i = 0;
    prog[i++] = (uint16_t)pio_encode_wait_gpio(false, phi2Pin);
    prog[i++] = (uint16_t)(pio_encode_wait_gpio(true, phi2Pin) | pio_encode_delay(WRITEPIO_LATE));
    prog[i++] = (uint16_t)(pio_encode_nop() | pio_encode_delay(31));
    prog[i++] = (uint16_t)(pio_encode_nop() | pio_encode_delay(31));
    prog[i++] = (uint16_t)(pio_encode_nop() | pio_encode_delay(31));
    prog[i++] = (uint16_t)pio_encode_jmp_pin(loop);
    prog[i++] = (uint16_t)pio_encode_mov(pio_osr, pio_pins);
    prog[i++] = (uint16_t)pio_encode_out(pio_null, 13);
    prog[i++] = (uint16_t)pio_encode_out(pio_x, 1);
    prog[i++] = (uint16_t)pio_encode_jmp_x_dec(loop);
    prog[i++] = (uint16_t)pio_encode_out(pio_null, 7);
    prog[i++] = (uint16_t)pio_encode_in(pio_osr, 5);
    prog[i++] = (uint16_t)pio_encode_in(pio_pins, 8);
    prog[i++] = (uint16_t)pio_encode_push(false, false);
}

#endif
