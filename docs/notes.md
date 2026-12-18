# Notes and ideas (2026-12-17)

These notes come from a discussion that started from "could the U64-II / Ultimate FPGA have a
SID filter that sounds like real chips, like residfp-grue does?" Nothing here has been built
or measured yet, unless it says so.

## 1. Goal

- The filter should sound like real 6581/8580 chips, **including the distortion**. That is
  a must, not an option.
- **Chip-to-chip variation** must be emulated: the same chip profiles as in residfp-grue
  (21 for the 6581, 6 for the 8580), selectable at run time.
- Ideally VICE (with residfp-grue) and the hardware use **the same profiles**, so they can
  be compared directly, and every newly fitted chip works on both.

## 2. Where the 6581 distortion comes from (in the residfp-grue model)

1. **The integrators:** the VCR transistor's current depends on the signal voltage, so the
   cutoff moves with the level. This is the main source.
2. **The op-amp's non-linear transfer** (the `opamp_rev` table).
3. **The summer and mixer**, which depend on how many voices go through the filter (the
   summer and mixer spread work in residfp-grue).

Non-linear curves create harmonics. The filter has to run at the SID clock rate (about
1 MHz), or near it, so that those harmonics don't alias into the audible range. Whether
250–500 kHz is enough is for the ablation study to answer.

## 3. The tables hold very little information (the key insight)

The 64K-entry tables in reSIDfp are a speed cache for a PC CPU, built from small source data
(`residfp-grue/src/FilterModelConfig6581.cpp`):

- The **op-amp curve** is a spline through **33 measured points** (`opamp_voltage`, line 52).
  The summer and mixer curves are built from the same points, shifted (around lines 254-295).
- The **VCR table** comes from one formula with a few parameters (line 345):
  `n_Is * log1p(exp(x))^2`, the transistor model.
- The **chip profiles** change parameters, not measured tables.

So the curves can be "faked" on hardware: as small tables with interpolation, piecewise
polynomials, or the 33 spline points with their coefficients (under 1 KB). The cost moves
from memory to computation.

## 4. Chip variation becomes parameters

| What varies in real chips | In emulation |
|---|---|
| Cutoff range and curve | VCR parameters (threshold voltage, transistor gain) |
| Distortion amount and character | op-amp gain/load, summer shift/spread, mixer spread |
| Resonance | resonance Q and strength |
| Volume steps, digi level | DAC ratio, wave offset |
| Filter capacitors (e.g. the SX-64's 2200 pF) | capacitor value (CAPS2200) |
| Slow DC drift | DC drift model; could also be parameters changing over time |

Design rule: **everything that varies between chips is a run-time parameter**, loaded by the
firmware, never a constant compiled into the hardware.

- The base data is shared by every chip of a type: the 33 op-amp points and the VCR
  formula for the 6581, and a separate small set for the 8580.
- One profile is a few dozen numbers. If a parameter can't be applied at run time (e.g.
  `summerShift` changes the spline points), the firmware computes a small per-chip copy of
  the curve when the profile is loaded.
- Several SIDs at once (stereo, 3–4 SIDs): each SID's state is tiny (the filter voltages
  plus a few registers). One pipeline or core can process the SIDs in turn. The limit is
  computation time, not memory.

The emulation can only reproduce what the model knows. Model improvements happen in the C
project (residfp-grue), and the hardware versions follow.

## 5. Finding the essential parts: an ablation study

- The reference is the full residfp-grue model with a fitted profile. Real chip recordings
  are the final reference.
- Switch off or simplify **one feature at a time**, for example:
  - a linear summer instead of the non-linear one;
  - a simpler VCR curve;
  - no DC drift;
  - an ideal DAC;
  - fewer op-amp points;
  - a lower internal filter rate.

  Render the same tunes, and compare.
- Comparison:
  - **ABX listening tests** decide;
  - spectral difference and perceptual metrics (e.g. ViSQOL) are for screening;
  - also check against the real chip recordings.
- Test material:
  - tunes that drive the filter hard (heavy distortion, high resonance, several voices
    through the filter);
  - filter sweeps;
  - digi samples;
  - quiet, clean filter use as a control.
- Result: a list of features with **audibility vs cost** (CPU cycles on the RP2354, logic
  and memory on the FPGA).
- **Record the reason for each reduction:**
  - "inaudible" reductions can go into every version;
  - "needed for CPU time" reductions apply to the RP2354 only, and must not limit the FPGA
    version.

## 6. The reduced C model

- **Fixed-point integer math**, so that each line corresponds to one hardware operation.
- Building blocks are **switchable**: the same curve as a table (good for the CPU) or as a
  polynomial (good for the FPGA), with the same result.
- The filter rate is a parameter.
- What stays in software (done once, when a profile is loaded): building the curves,
  splines and logs, and computing parameters.
- What runs every cycle: the integrator step, the summer, the mixer and the op-amp lookups.
- reSIDfp's per-cycle part is already integer math (16-bit tables), and closed-form with
  **no iteration**, so it pipelines well.
- This reduced model is the reference for both the PD-SID firmware and the VHDL.

## 7. Target 1: PD-SID (RP2354)

The RP2354 is an RP2350 with **2 MB of flash built in**:

- two cores at 150 MHz, often overclockable much higher (stability has to be tested per
  unit);
- Cortex-M33 cores with a single-precision FPU and DSP instructions (dual 16-bit MAC), or
  Hazard3 RISC-V cores, chosen at boot;
- 520 KB of SRAM, so the tables fit, unlike on the FPGA;
- PIO blocks, for timing-exact C64 bus handling;
- **no DAC**: the audio goes out through PWM + RC, or an external DAC/I2S. On the PD-SID
  this is unknown.

The budget: about 150 CPU cycles per SID cycle per core at 150 MHz. Voices, envelopes and the
bus also need time, so the **reduced model is needed here for speed**. That makes the PD-SID
a good forcing function for the reduction. Split the work between the cores, e.g. core 0
for the bus, voices and envelopes, and core 1 for the filter.

- Measure cost exactly with the M33 cycle counter (DWT CYCCNT).
- A **Pico 2 board** (the same RP2350 family) is enough for speed measurements before
  touching the PD-SID.
- Similar SID replacements run reSID on the RP2040 (e.g. SIDKick pico, from memory). It
  hasn't been checked how much of the filter they emulate.

### Reverse engineering the PD-SID (its firmware source isn't available)

From easiest to hardest:

1. **`picotool info -a`** in BOOTSEL mode. Firmware built with the Pico SDK often contains
   "binary info" with the program name and version, and often the **pin assignments**.
2. **Back up the original firmware first**: `picotool save -a pd-sid-original.bin`. That
   only works if secure boot / OTP read-locks aren't set; check with `picotool info` and
   `picotool otp`.
   - Keep the backup private; it's the author's work.
   - The RP2350 boot ROM is in mask ROM, so the device can't normally be bricked, unless
     secure boot has been locked with OTP fuses.
3. **Trace the board with a multimeter:** from the SID socket pins (A0–A4, D0–D7, R/W, CS,
   Φ2, RES, audio out, POT X/Y) to the RP2354 pins, using the datasheet pinout (RP2354A has
   30 GPIOs, RP2354B 48). Also identify the audio output path and the clock source. Good
   photos of both sides of the board help.

Legal line (not legal advice):

- Learn the pinout and timing, but **write your own code**, and don't copy the original
  firmware's code.
- The multimeter route (as done: `firmware/pinfinder`) avoids the question.

Also worth trying: **ask the PD-SID's author** for the pinout or schematic.

## 8. Target 2: FPGA (U2+ for development, U64-II as the goal)

- An FPGA has **only digital logic**: lookup tables, flip-flops, memory blocks, multipliers
  and PLLs. No resistors or capacitors.
  - The analog parts are emulated as math: a capacitor is an integrator
    (`v += i * dt`), a resistor is a conductance multiplication.
  - The only real analog part is the board's output stage (a DAC, or PWM + RC).
- The current UltiSID filter (`1541ultimate/fpga/sid6581/vhdl_source/sid_filter.vhd`):
  - a **linear** digital state-variable filter, with one shared multiplier and a microprogram;
  - the cutoff curve is a RAM table loaded by the firmware (`software/io/audio/audio_select.cc`,
    `sid_coeff.c`), and resonance comes from `Q_table.vhd`;
  - no distortion.

### U2+ resources

Cyclone IV EP4CE22, at 50 MHz. These figures are from the 2026-11-13 IDE64 build, which has
**no UltiSID**, because that local build drops it to make room for IDE64. The stock U2+ build
has a stereo UltiSID.

| | Used | Total |
|---|---|---|
| Logic elements | 20,990 | 22,320 (94%) |
| M9K memory blocks (9 Kbit each) | 51 | 66 (15 free, about 17 KB) |
| 9-bit multipliers | 6 | 132 |

Memory is counted in **blocks**, not bits, because a block can't be shared between two
functions.

Blocks that could be dropped in a "SID lab" build:

| Block | Logic elements | M9K | Notes |
|---|---|---|---|
| Second drive | 3,390 | 2 | `g_dual_drive => false`; the largest logic saving |
| Sampler | 2,221 | 3 | |
| IEC processor | 441 | 7 | SoftIEC and printer; the 1541 emulation stays |
| IDE64 | 653 | 8 | already off in a SID build |
| Tape play + record | 650 | 4 | |
| Ethernet | — | 3 | only if the network isn't needed |
| Command interface | — | 2 | UCI |
| ACIA | 313 | 1 | |
| Old filter cutoff table | — | ~4 per SID | estimate; freed when the new filter replaces it |

USB host (7), the CPU and its memory (5), the cartridge logic (2) and DDR2 (1) can't be
dropped.

Other ways to save memory:

- keep the tables in the external DDR2, with a small on-chip cache (the signal changes
  slowly, so lookups stay near the previous one);
- compute instead of store (polynomials on the multipliers);
- share the tables between SIDs that use the same profile.

The time budget is about 50 clocks per SID cycle at 50 MHz, so the filter has to be
pipelined, and shared between SIDs in time slots.

A stock U2+ build (UltiSID on, IDE64 off) would give the real starting point. It hasn't
been built yet.

### Porting

- It's a **reimplementation**, not a translation.
- The VHDL is written from the reduced C model, with a simulation testbench (GHDL) that
  compares **bit-exactly** with the C model.
- Then it's tested on the U2+, against VICE with the same profile.
- The U64-II needs a tester with that hardware, and Gideon's interest. The same VHDL should
  port there with modest changes.
- Realistic size: the VHDL is a medium project, weeks rather than days.

## 9. Licensing

- residfp is **GPL v2**, so firmware that uses it must also be released under the GPL.
- The PD-SID's original firmware: write your own code; don't copy theirs.
- Gideon's VHDL carries his own copyright notice ("not supposed to be used in other projects
  without written permission"). Feeding GPL-model-derived data into his design is a different
  case from porting GPL code into it. **Talk to Gideon early**, before any VHDL work. The
  ablation results would make a strong case.
