// buscap: log the C64's SID accesses on the PD-SID, over USB. No sound.
//
// The first test of the bus in the C64. The board never drives a pin: the data bus, the
// address, R/W, /CS, Φ2 and /RES are only read, so the C64 sees an empty socket (reads of
// $D419-$D41C return whatever floats on the bus).
//
// PIO0 samples all GPIOs once in every Φ2 cycle, about 330 ns after Φ2 rises (where the
// write data is valid), and core 1 counts the samples, so every access gets its cycle.
// Core 0 prints them over USB in VICE's "dump" sound device format:
//
//   <Φ2 cycles since the previous write> <register> <value>      one line per write
//   r <Φ2 cycles since the previous write> <register> <value>    a read (the value floats;
//                                                                 reads don't reset the count)
//   # ...                                                         status
//
// Pins (docs/pd-sid-hardware.md): D0-D7 = GPIO 0-7, /CS = 13, Φ2 = 15, R/W = 16 (high =
// read), /RES = 17, A0-A4 = 21-25.
//
// Copyright (C) 2026 Jarkko Lehti. GPL v2 or later.

#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/pio.h"
#include "hardware/sync.h"

#define PIN_CS   13
#define PIN_PHI2 15
#define PIN_RW   16
#define PIN_RES  17

// ~330 ns after Φ2 rises at 150 MHz (6.7 ns per PIO cycle): the edge (~2), 32 + 16 + 1
#define SAMPLE_DELAY_A 31
#define SAMPLE_DELAY_B 15

// An access, as core 1 found it
typedef struct
{
    uint32_t delta;     // Φ2 cycles since the previous write
    uint8_t reg;        // 0-31, bit 7 set for a read
    uint8_t value;
    uint8_t flags;      // 1: /RES went low before it, 2: up again
} Access;

#define RING_BITS 14
#define RING_SIZE (1u << RING_BITS)
static Access ring[RING_SIZE];
static volatile uint32_t ringHead;      // written by core 1
static volatile uint32_t ringTail;      // written by core 0
static volatile uint32_t lostAccesses;  // the ring was full
static volatile uint32_t rxStalls;      // the PIO FIFO was full: Φ2 cycles lost
static volatile uint64_t totalCycles;

static PIO pio = pio0;
static uint sm;

static void pioStart(void)
{
    // the program, assembled here (no pioasm)
    uint16_t prog[] = {
        pio_encode_wait_gpio(false, PIN_PHI2),
        pio_encode_wait_gpio(true, PIN_PHI2),
        pio_encode_nop() | pio_encode_delay(SAMPLE_DELAY_A),
        pio_encode_nop() | pio_encode_delay(SAMPLE_DELAY_B),
        pio_encode_in(pio_pins, 32),        // autopush
    };
    const pio_program_t program = { .instructions = prog, .length = count_of(prog), .origin = -1 };
    const uint offset = pio_add_program(pio, &program);
    sm = pio_claim_unused_sm(pio, true);

    pio_sm_config c = pio_get_default_sm_config();
    sm_config_set_wrap(&c, offset, offset + program.length - 1);
    sm_config_set_in_pins(&c, 0);
    sm_config_set_in_shift(&c, false, true, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c, 1.f);
    pio_sm_init(pio, sm, offset, &c);       // all pins stay inputs
    pio_sm_set_enabled(pio, sm, true);
}

// Core 1: the bus loop, with the interrupts off
static void __not_in_flash_func(busLoop)(void)
{
    save_and_disable_interrupts();
    const uint32_t stallBit = 1u << (PIO_FDEBUG_RXSTALL_LSB + sm);
    uint32_t delta = 0;
    uint64_t cycles = 0;
    uint32_t head = 0;
    uint8_t flags = 0;
    bool inReset = false;
    for (;;)
    {
        while (pio_sm_is_rx_fifo_empty(pio, sm))
            ;
        const uint32_t w = pio->rxf[sm];
        delta++;
        cycles++;
        if ((cycles & 0xffff) == 0)
        {
            totalCycles = cycles;
            if (pio->fdebug & stallBit)
            {
                pio->fdebug = stallBit;
                rxStalls++;
            }
        }
        const bool res = !(w & (1u << PIN_RES));
        if (res != inReset)
        {
            inReset = res;
            flags |= res ? 1 : 2;
        }
        if (w & (1u << PIN_CS))
            continue;
        if (head - ringTail >= RING_SIZE)
        {
            lostAccesses++;
            continue;
        }
        Access* a = &ring[head & (RING_SIZE - 1)];
        a->delta = delta;
        a->reg = (uint8_t)(((w >> 21) & 31) | ((w >> PIN_RW) & 1) << 7);
        a->value = (uint8_t)w;
        a->flags = flags;
        __dmb();
        ringHead = ++head;
        if (!(w & (1u << PIN_RW)))
            delta = 0;      // VICE's dump counts from write to write
        flags = 0;
    }
}

// The self-test (key 't'): a fake bus through the input overrides. No pin is driven: the
// override only changes what the PIO sees. 2000 writes, register i % 25 = i & 255, one every
// 7 cycles, and a read of $19 after every 10th write. Expected: "7 r v" lines (the reads:
// "r 3 25 x").
static void setIn(uint pin, bool high)
{
    gpio_set_inover(pin, high ? GPIO_OVERRIDE_HIGH : GPIO_OVERRIDE_LOW);
}

static void busCycle(bool cs, bool read, uint reg, uint value)
{
    setIn(PIN_PHI2, false);
    setIn(PIN_CS, !cs);
    setIn(PIN_RW, read);
    for (uint b = 0; b < 5; b++)
        setIn(21 + b, (reg >> b) & 1);
    for (uint b = 0; b < 8; b++)
        setIn(b, (value >> b) & 1);
    busy_wait_us_32(2);
    setIn(PIN_PHI2, true);
    busy_wait_us_32(2);
}

static void selfTest(const uint* pins, unsigned n)
{
    printf("# self-test: 2000 writes\n");
    setIn(PIN_RES, true);
    for (int i = 0; i < 2000; i++)
    {
        for (int k = 0; k < 6; k++)
            busCycle(false, false, 0, 0);
        busCycle(true, false, (uint)(i % 25), (uint)(i & 255));
        if (i % 10 == 9)
        {
            busCycle(false, false, 0, 0);
            busCycle(false, false, 0, 0);
            busCycle(true, true, 0x19, 0);
            for (int k = 0; k < 4; k++)
                busCycle(false, false, 0, 0);
        }
    }
    setIn(PIN_PHI2, false);
    for (unsigned i = 0; i < n; i++)
        gpio_set_inover(pins[i], GPIO_OVERRIDE_NORMAL);
    printf("# self-test done\n");
}

int main(void)
{
    stdio_init_all();

    // all bus pins: plain inputs, no pulls (the C64 drives them)
    const uint pins[] = { 0, 1, 2, 3, 4, 5, 6, 7, PIN_CS, PIN_PHI2, PIN_RW, PIN_RES,
                          21, 22, 23, 24, 25 };
    for (unsigned i = 0; i < count_of(pins); i++)
    {
        gpio_init(pins[i]);
        gpio_set_dir(pins[i], GPIO_IN);
        gpio_disable_pulls(pins[i]);
    }

    pioStart();
    multicore_launch_core1(busLoop);

    uint32_t tail = 0;
    uint64_t lastCycles = 0;
    uint32_t lastLost = 0, lastStalls = 0;
    absolute_time_t nextStatus = make_timeout_time_ms(1000);
    for (;;)
    {
        const int key = getchar_timeout_us(0);
        if (key == 't')
            selfTest(pins, count_of(pins));
        while (tail != ringHead)
        {
            __dmb();
            const Access a = ring[tail & (RING_SIZE - 1)];
            ringTail = ++tail;
            if (a.flags & 1)
                printf("# reset low\n");
            if (a.flags & 2)
                printf("# reset high\n");
            if (a.reg & 0x80)
                printf("r %lu %u %u\n", (unsigned long)a.delta, a.reg & 31, a.value);
            else
                printf("%lu %u %u\n", (unsigned long)a.delta, a.reg, a.value);
        }
        if (absolute_time_diff_us(nextStatus, get_absolute_time()) >= 0)
        {
            nextStatus = delayed_by_ms(nextStatus, 1000);
            const uint64_t c = totalCycles;
            const uint32_t lost = lostAccesses, stalls = rxStalls;
            printf("# %llu phi2 cycles/s, lost %lu, PIO stalls %lu\n",
                   (unsigned long long)(c - lastCycles), (unsigned long)(lost - lastLost),
                   (unsigned long)(stalls - lastStalls));
            lastCycles = c;
            lastLost = lost;
            lastStalls = stalls;
        }
    }
}
