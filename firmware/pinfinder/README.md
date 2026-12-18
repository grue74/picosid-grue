# pinfinder

A test firmware for the PD-SID. It finds which RP2354 GPIO goes to which SID socket pin,
EXT IN (pin 26) included. It never drives a pin; it only switches the internal pull
resistors (about 50 kOhm).

## Build

    cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build

The result is `build/pinfinder.uf2`. The SDK is found at `../../../pico-sdk`, or set
`PICO_SDK_PATH`.

## Flash

1. Take the PD-SID out of the C64.
2. Hold the BOOT button, plug in USB-C, and release the button.
3. Copy `pinfinder.uf2` to the RP2350 drive.

To go back to the original firmware, copy its .uf2 (from the PD-SID release archive) the
same way.

## Use

- Open the new COM port in PuTTY (Serial, any speed). Then press `h`.
- The socket's GND is pin 14. Pin numbers are as on a SID: pin 1 is next to the notch.
- **Don't connect pin 25 (VCC) or pin 28 (VDD) to anything.** They may be the board's
  power input, and shorting them to GND would short the supply.

Commands:

| Key | What it does |
|---|---|
| `s` | Reads every GPIO with pull-up and with pull-down. "follows pull" means the pin isn't held by anything strong. "held HIGH/LOW" means the board holds it there (resistor, transistor, regulator). |
| `w` | Walk: one GPIO pulled up, the rest pulled down, next one every 3 s. With the meter's black lead on pin 14, the socket pin wired to the current GPIO reads about 3.3 V, and the others about 0 V. `+` and `-` step by hand. |
| `l` | Listen: all GPIOs pulled up. Touch a socket signal pin to pin 14 with a wire, and the GPIO that goes LOW is printed. This is the fastest way: go through pins 1–27 (except 14 and 25). |
| `a` | ADC voltages on GPIO 26–29, with the pulls off. |
| `x` | Idle: all pulls off. |

A socket pin that never shows up is either not connected or connected through a part (for
example a transistor, or the audio output's RC filter). Then measure resistance from it to
the board's parts.
