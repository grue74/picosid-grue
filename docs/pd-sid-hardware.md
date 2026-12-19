# PD-SID hardware

What we know about the board: from its public release notes, photos, and our own
measurements on it. How picosid uses the pins is at the top of
`firmware/picosid/picosid.cpp`.

## The board (from the PD-SID release notes)

- **Rev 1.5**, "design by Matthias", uni64.com. It fits a 28-pin DIP socket, with a
  **USB-C connector** on a tab past the socket's end.
- Flashing:
  - A **BOOT button**: hold it while plugging in USB, and the RP2350 boot drive appears.
    This is ordinary BOOTSEL mode, so `picotool` works over USB, and so do a backup
    (`picotool save`) and .uf2 files. No C64 is needed.
  - Two 5-pin through-hole headers, one by the socket notch and one by the USB-C
    connector. Shorting pins 1 and 3 of either header does the same as the button.
    These are probably GND and QSPI_SS. The other pins aren't documented; they could be
    SWD and power, to check with a meter.
- The original firmware can also be updated from the C64.
- An "ENV FIX" option on the Rev 1.5 board (a solder jumper, below).

## Top side (photo `docs/photos/pdsid-top.jpeg`)

- **RP2354A** (QFN-60, 30 GPIOs, 2 MB flash inside), marked "RP2354A0A4". The chip's own
  ID register's revision field reads as "A3" in picosid's `i`, but the marking says A4
  (the two share that field); whether RP2350-E9 applies is unverified (it's fixed in A4).
- **12.0 MHz crystal**, the SDK default.
- **"ENV FIX" solder-jumper pads**, below the RP2354; probably GPIO 9 (open on this board:
  pinfinder saw GPIO 9 follow both pulls).
- **BOOT button** next to the USB-C connector, and the two unpopulated 5-pin headers
  (pin 1 marked): one by the socket notch, one above the USB-C connector.
- **Power section**, at the notch end next to the VDD/AUDIO pins: a SOT-23-5 regulator,
  a power part (a diode or an inductor), and large capacitors. It probably makes 3.3 V
  from the SID's VDD (pin 28) or VCC (pin 25); to check.
- **Left side, by the socket's pins 5–9** (RES, Φ2, R/W, CS, A0): three resistors marked
  "361" and two SOT-23 transistors. Their job is unknown; candidates are level shifting or
  input protection, or the audio output stage. (The RP2350's normal GPIOs are 5 V tolerant,
  but not the ADC pins GPIO 26–29: those are the audio and pot pins here.)
- A row of small holes across the board, with notches in both edges (seen in the underside
  photo too), looks like a break line: the USB-C tab can probably be **broken off**. Then
  only the two 5-pin headers are left for flashing.

## Pinout (measured with pinfinder)

The board was out of the C64, powered from USB, running `firmware/pinfinder`. In listen
mode, each socket pin was touched to pin 14 (GND) in order. The GPIOs answered in the SID
pinout order:

| Socket pin | SID signal | GPIO |
|---|---|---|
| 5 | RES | 17 |
| 6 | Φ2 | 15 |
| 7 | R/W | 16 |
| 8 | CS | 13 |
| 9–13 | A0–A4 | 21–25 |
| 15–22 | D0–D7 | 0–7 |
| 23 | POT Y | 29 |
| 24 | POT X | 28 |

- Each of these pulled its GPIO low against the GPIO's internal pull-up.
- No GPIO answered for pins 1–4 (the filter capacitor pins), 26 (EXT IN) or 27 (AUDIO OUT).
- **Audio out:** GPIO 26 (PWM), through the board's output stage to pin 27 (picosid
  plays through it).
- **EXT IN isn't wired to any GPIO.** It's either unconnected or goes only into the analog
  output stage.
- In the status test, all 30 GPIOs followed both pulls: no GPIO is held by a strong
  external pull or a driver.
- GPIOs 8, 9 (the ENV FIX pads, probably), 10–12, 14, 18–20 and 27 aren't connected to any
  socket pin.
- On the A package, the ADC pins are GPIO 26–29: here the audio and the pots.

## To check on the board

- The ENV FIX pads: confirm with pinfinder's listen mode that bridging them pulls GPIO 9 low.
- The two 5-pin headers: which pins are GND, QSPI_SS, SWD and 3V3.
- The audio output stage from GPIO 26 to pin 27: the "361" resistors and the two SOT-23
  transistors next to the socket are the likely parts.
- **The POT lines** (GPIO 28/29): picosid measures them as a SID does (PIO: ~256 Phi2
  cycles low, then counts until the pin reads high). Paddles work in a C64/C128; on the
  Ultimate 64 Elite-II they don't reach the SID sockets (picoconf.md).
- **EXT IN (SID pin 26):** no GPIO. Check with a meter whether it's unconnected or goes
  into the output stage. Reading EXT IN would need a hardware mod (EXT IN to GPIO 27
  through a coupling capacitor and a bias divider). The 8580 digi boost can still be
  emulated as a fixed external input value.
- The underside (photo `docs/photos/pdsid-bottom.jpeg`) shows almost no traces; the board
  is probably 4-layer, so use a meter for the rest.
