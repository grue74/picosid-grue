// pinfinder: find out how the PD-SID's RP2354 GPIOs connect to the SID socket pins.
//
// The board must be out of the C64, powered from USB only. Talk to it with a serial
// terminal (e.g. PuTTY) on the USB serial port it shows up as.
//
// Safety: no pin is ever driven. Everything is done with the internal pull-up and
// pull-down resistors (about 50 kOhm), so nothing can be overloaded whatever a pin is
// wired to.
//
// Copyright (C) 2026 Jarkko Lehti. GPL v2 or later.

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "hardware/gpio.h"

#define NUM_PINS 30            // RP2354A: GPIO 0-29
#define WALK_INTERVAL_MS 3000

// Each pin's use as measured (docs/pd-sid-hardware.md), for the printouts.
static const char *known[NUM_PINS] = {
    "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7",
    "?", "ENV FIX?", "?", "?", "?", "/CS", "?", "PHI2",
    "R/W", "/RES?", "?", "?", "?", "A0", "A1", "A2",
    "A3", "A4", "AUDIO (PWM)", "? (ADC1)", "POT X", "POT Y",
};

enum mode { MODE_IDLE, MODE_WALK, MODE_LISTEN };

static void all_inputs(bool up, bool down) {
    for (uint pin = 0; pin < NUM_PINS; pin++) {
        gpio_init(pin);                 // SIO input, pad isolation off
        gpio_set_pulls(pin, up, down);
    }
}

static uint32_t read_all(void) {
    return gpio_get_all() & ((1u << NUM_PINS) - 1);
}

static void help(void) {
    printf("\npinfinder: PD-SID GPIO to socket pin mapping (pulls only, nothing driven)\n"
           "  s  status: classify every GPIO (follows pull, or held by the board)\n"
           "  w  walk: one GPIO pulled up, the rest pulled down; next one every %d s\n"
           "  +  walk: next GPIO now (stops the timer)   -  previous GPIO\n"
           "  l  listen: all pulled up; reports every change (touch a socket pin to GND)\n"
           "  a  ADC: voltages on GPIO 26-29\n"
           "  x  idle: all pulls off\n"
           "  h  this help\n", WALK_INTERVAL_MS / 1000);
}

// Read every pin with pull-ups, then with pull-downs. A pin that follows the pull is
// not driven by anything strong (or is open); one that doesn't is held by the board.
static void status(void) {
    all_inputs(true, false);
    sleep_ms(20);
    uint32_t with_up = read_all();
    all_inputs(false, true);
    sleep_ms(20);
    uint32_t with_down = read_all();
    all_inputs(false, false);

    printf("\nGPIO  pull-up  pull-down  verdict       use\n");
    for (uint pin = 0; pin < NUM_PINS; pin++) {
        int u = (with_up >> pin) & 1, d = (with_down >> pin) & 1;
        const char *verdict = (u && !d) ? "follows pull"
                            : (u && d)  ? "held HIGH"
                            : (!u && !d) ? "held LOW"
                            : "odd (inverts)";
        printf("%4u  %7d  %9d  %-13s %s\n", pin, u, d, verdict, known[pin]);
    }
}

static void walk_set(uint target) {
    for (uint pin = 0; pin < NUM_PINS; pin++) {
        gpio_init(pin);
        gpio_set_pulls(pin, pin == target, pin != target);
    }
    printf("walk: GPIO %2u pulled UP (about 3.3 V on an open pin), all others down   [%s]\n",
           target, known[target]);
}

static void adc_report(void) {
    adc_init();
    printf("\n");
    for (uint pin = 26; pin < 30; pin++) {
        adc_gpio_init(pin);             // digital input off, pulls off
        adc_select_input(pin - 26);
        sleep_ms(2);
        uint32_t sum = 0;
        for (int i = 0; i < 64; i++) sum += adc_read();
        float volts = (sum / 64.0f) * 3.3f / 4095.0f;
        printf("GPIO %u (ADC%u): %.3f V   [%s]\n", pin, pin - 26, volts, known[pin]);
    }
    all_inputs(false, false);
}

int main(void) {
    stdio_init_all();
    all_inputs(false, false);

    enum mode mode = MODE_IDLE;
    uint walk_pin = 0;
    bool walk_auto = false;
    absolute_time_t next_step = nil_time;
    uint32_t last = 0;
    bool was_connected = false;

    while (true) {
        bool connected = stdio_usb_connected();
        if (connected && !was_connected) {
            sleep_ms(100);
            help();
        }
        was_connected = connected;

        int c = getchar_timeout_us(10000);
        switch (c) {
        case 'h': case '?': help(); break;
        case 's': mode = MODE_IDLE; status(); break;
        case 'a': mode = MODE_IDLE; adc_report(); break;
        case 'x':
            mode = MODE_IDLE;
            all_inputs(false, false);
            printf("idle: all pulls off\n");
            break;
        case 'w':
            mode = MODE_WALK; walk_auto = true; walk_pin = 0;
            walk_set(walk_pin);
            next_step = make_timeout_time_ms(WALK_INTERVAL_MS);
            break;
        case '+': case '-':
            if (mode != MODE_WALK) { mode = MODE_WALK; walk_pin = 0; }
            else walk_pin = (walk_pin + (c == '+' ? 1 : NUM_PINS - 1)) % NUM_PINS;
            walk_auto = false;
            walk_set(walk_pin);
            break;
        case 'l':
            mode = MODE_LISTEN;
            all_inputs(true, false);
            sleep_ms(20);
            last = read_all();
            printf("listen: all pulled up. Pins reading LOW now:");
            for (uint pin = 0; pin < NUM_PINS; pin++)
                if (!((last >> pin) & 1)) printf(" %u", pin);
            printf("\n");
            break;
        default: break;
        }

        if (mode == MODE_WALK && walk_auto && time_reached(next_step)) {
            walk_pin = (walk_pin + 1) % NUM_PINS;
            walk_set(walk_pin);
            next_step = make_timeout_time_ms(WALK_INTERVAL_MS);
        }

        if (mode == MODE_LISTEN) {
            uint32_t now = read_all();
            if (now != last) {
                sleep_ms(5);            // let a touched wire settle
                now = read_all();
                uint32_t changed = now ^ last;
                for (uint pin = 0; pin < NUM_PINS; pin++)
                    if ((changed >> pin) & 1)
                        printf("GPIO %2u: %s   [%s]\n", pin,
                               ((now >> pin) & 1) ? "back HIGH" : "LOW", known[pin]);
                last = now;
            }
        }
    }
}
