# buscap

The first test of the bus in the C64: the PD-SID logs every SID access over USB. **No
sound**, and the C64 sees an empty socket: no pin is ever driven, so reads of $D419–$D41C
return whatever floats on the bus.

## Build and flash

    cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build

Copy `build/buscap.uf2` to the RP2350 drive (BOOT button, or 1200 baud on the serial port).

## Use

- The PD-SID in the C64's socket, USB-C connected to the PC as well.
- Open the serial port (any speed). Every second a status line comes:
  `# <Φ2 cycles/s> phi2 cycles/s, lost <n>, PIO stalls <n>`. With the C64 on it should
  read about 985248 (PAL) and 0 lost.
- Writes come one per line in VICE's dump format, `<cycles since the previous write>
  <register> <value>`; reads as `r ...`; `# reset low/high` when /RES changes.
- Key `t`: a self-test without the C64. A fake bus through the RP2350's input overrides
  (nothing is driven): 2000 writes and 200 reads. Save the log and check it with
  `python selfcheck.py log.txt` (expected: 0 wrong).

## Compare with VICE

Play a tune on the C64 while the log is saved, and dump the same tune in VICE (the dump
sound device), then:

    python firmware/host/capcompare.py capture.txt tune.dump

It aligns the two by the first 32 writes they share, then reports how many writes agree
in register and value, and how far the cycle deltas are from VICE's.
