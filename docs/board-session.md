# The next board session (runbook)

The board is stuck on the first picosid build (its USB never started), so it needs the
BOOT button once. After that, everything runs from the PC with
`firmware/tools/board.ps1` (PowerShell: `status`, `flash <uf2>`, `send <keys> <seconds>`,
`listen <seconds>`; it finds the COM port itself).

## 1. Back on USB (the user)

Unplug the PD-SID's USB, hold BOOT while plugging it back in, release.
`board.ps1 status` should show the boot drive.

## 2. The sound firmware, without the C64

```powershell
board.ps1 flash firmware/picosid/build/picosid.uf2
```

- It waits for the console and checks that the board stays on USB for 25 s. The firmware
  has two ways back to BOOTSEL:
  - USB never mounted within 20 s. Only on the first boot after a UF2 copy, so a C64
    without a PC on USB plays normally.
  - The watchdog: a core stuck for 2 s.
- **If it goes back to BOOTSEL:** one of the fallbacks fired. Flash buscap
  (`firmware/buscap/build/buscap.uf2`) instead, and come back to picosid after the C64
  test.

```powershell
board.ps1 send t 40     # the self-test
board.ps1 send i 3      # the settings
```

- **The self-test** plays the test dump (gloria, 8 s) through both cores as packed bus
  words. It must say **MATCH** against the PC's hash (PIPE_STEP_HASH).
- **The speed line** gives core 0's CPU cycles per SID cycle. The budget is 280; the
  estimate is about 190. That is the first real measurement of the whole core 0 path.
- **The status lines** come once a second: frames/s, dropped, PIO stalls, ring max,
  resyncs. Without a C64, Φ2 floats, so frames/s means nothing here.
- **The settings:** the first boot finds none, so `i` gives the defaults (profile 13,
  sample loudness as the chip, POTs as a SID).
- **The profile:** `i` also prints the profile, its build time at power-on (unmeasured:
  the PC takes 8 ms, so maybe a second or a few) and the heap. On profile 13 it must say
  **identical to the PC's build**, and the self-test then runs on the board's own build.
  If it says DIFFERS, the board's double math rounds differently somewhere. Get the
  details:

  ```powershell
  board.ps1 send d 40 > boarddump.txt
  python firmware/host/pfdump.py boarddump.txt out/boarddump
  firmware/host/build/pfbuild out/pcbuild 3
  python firmware/host/pfcompare.py out/boarddump out/pcbuild
  ```
- **If the profile build misbehaves** (no console, a hang, a crash at power-on): flash
  `firmware/picosid/build-reference/picosid.uf2` instead. It doesn't build profiles and
  plays the PC's profile 13 from flash, so the rest of the session can go on.
- **A profile switch** (later, from BASIC, `docs/config-protocol.md`): the sound stops for
  the build, then goes on.

## 3. The bus capture in the C64

```powershell
board.ps1 flash firmware/buscap/build/buscap.uf2
```

Then the plan in `firmware/buscap/README.md`. With the PD-SID in the C64 (USB may stay
connected), play a tune that also has a VICE dump, capture it, and compare with
`firmware/host/capcompare.py`.

## 4. picosid in the C64: the first sound

```powershell
board.ps1 flash firmware/picosid/build/picosid.uf2
board.ps1 listen 30
```

- Play a tune. In the status lines, frames/s should be about 246,000 (at 1/4 rate), with
  dropped 0 and PIO stalls 0.
- Reads aren't answered yet: a tune that reads OSC3/ENV3 (or a game that uses them for
  random numbers) behaves differently.
- A config test from BASIC (see `docs/config-protocol.md`): the key, then command 3
  (sample loudness) value 20. The console prints the command and the settings.

## If something is off

- **No console after a flash:** `board.ps1 status`. The BOOT button is still the way back.
- **Self-test DIFFER:** the step count and hash are printed. Compare with
  `firmware/host/build/pipecheck.exe`, run in `firmware/picosid/gen`.
- **Dropped frames in the C64:** core 1 is too slow there, even at 1/4 (the lowest rate
  that is safe on every profile). Note the status lines; that needs work on the filter's
  step, not a lower rate.
