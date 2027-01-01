# Next steps

Updated 2026-12-17.

## Decisions so far

- **The quality bar is "sounds acceptable, like a real SID"**, judged by ear. Bit-exactness
  with residfp-grue isn't the goal; it's only a tool for development.
- **The filter (with its distortion) matters most.** It gets core 1 to itself. The voices
  and the bus share core 0. When something has to give, it's the voices' fine details.
- **The 8580 can be a separate firmware build** if that is easier (the user, 2026-12-17).
  The two filters don't have to share code, tables or RAM in one image; the 6581 build
  comes first.
- Measured on the PD-SID (`firmware/bench`):
  - residfp's per-cycle voice code costs about 410 CPU cycles per SID cycle: waveform clock
    76, envelope clock 119, voice output 241. The budget is about 280 at 276 MHz.
  - residfp's filter tables need about 6–7 MB; the RP2354 has 520 KB of RAM. So the reduced
    filter is required, not optional.
- The overclock to 276 MHz at 1.30 V ran fine.
  **Since 2026-12-18: 300 MHz at 1.30 V** (Doped Cows, below; budget ~304).

## A. The PD-SID hardware: done

- The pinout is measured and confirmed: `docs/pd-sid-hardware.md`.
- Flashing works over USB (BOOT button, or 1200 baud on the serial port to reboot into
  BOOTSEL).
- Still open, but not needed for now: the audio output stage, EXT IN (not on any GPIO), and
  the two 5-pin headers.

## B. Can it sound like a SID? (on the PC first)

1. Done: a host build of the full residfp-grue model (`firmware/host/refrender`), with
   ablation switches in the project's residfp copy (`firmware/host/ablate.sh`, `screen.py`).
2. Done, ablation (2026-12-17), "6581R4AR 3488 grue" and "6581 average (16 chips)", 7 tunes:
   - Inaudible by the numbers: 1K-entry tables (linear interpolation), no op-amp load, the
     plain solve() instead of solveVth(), the spreads in single precision.
   - Essential: the summer spread (the drive); off, it is a clearly audible difference.
   - Borderline: the filter at half rate (plain point sampling).
   - **The user's listening verdict: the "cheap" model (float spreads, plain solve, no
     op-amp load, 1K tables, full rate) sounds good enough** on all the test tunes; the
     control (summer spread off) was obvious. The cheap model is the baseline for the board.
   - **Correction (2026-12-17):** the plain solve() also drops the chip's **Vth offset**.
     Both listening profiles have VthOffset 1 (about zero), so it didn't show there. On
     profiles with a large one it is very audible: "6581R3 4885 Trurl" (-390) LSD 5–19 dB,
     "6581 0784 Trurl" (+200) 3–7 dB. The fixed filter keeps the offset (below).
3. Done (2026-12-17): the fixed-point 6581 filter, `firmware/core/pfilter6581.{c,h}`.
   It is plain C99 with integers only per cycle, and 6581 only.
   - The cheap model (no op-amp load; 1K-entry tables, linear interpolation; full rate),
     **plus the Vth offset**: the VCR gate table is built per profile from the shifted
     Vddt. That is solveVth() without the memo or the sqrt, so it costs the same as the
     plain solve. Its first 1024 entries are stored at full resolution: interpolated, a
     sqrt that close to 0 was up to 512 units off (now 2 at most).
   - The summer and mixer spreads are exact integer math with no divisions:
     `(n Vddt - n v')^2 = B^2 + strength (n Q - sum^2)`. One 64-bit integer sqrt each.
   - Input per voice: the voice output in Q15 (waveform DAC x envelope DAC) and the
     envelope byte (for the voice DC). Oscillator leak isn't included: no 6581 profile uses it.
   - Parameter block: 181 KB, mostly the 16 resonance and 16 volume tables. For B3 it is
     exported from residfp's built tables (`firmware/host/fixedfilter.cpp`).
   - Checks (`refrender --fixed-check` / `--fixed-filter`, `screen.py <root> <ref> <variants>`):
     - One step from the same state as residfp's filter, all 25 6581 profiles x 2 tunes:
       at most 7 units of 65536 apart (mostly 2–5), mean 0.1–0.5. The causes: the Q15
       voice inputs, the table-based vs exact gate voltage, and rounding.
     - With no switches, refrender's output is byte-identical to before the hooks.
     - Full renders vs the reference, 4 profiles x 6–7 tunes: LSD 0.0–0.3 dB, null
       35–65 dB. That is as close as the approved "cheap" variant on the two listening
       profiles, and far closer on the large-Vth ones (cheap: 3–19 dB). The audible
       yardstick, summer spread off, is 1.5–6 dB.
   - **The user's listening verdict (2026-12-17): good enough.** Blind A/B, full vs fixed:
     two R4s with heavy drive (R4AR 3488 grue, R4AR 3789 Trurl) and two light chips with
     Vth -390 mV (R3 0686 grue, R3 4885 Trurl), 3 tunes each. The fixed filter is the
     filter for the board.
   - Still open: building the tables on the board from a profile (now on the PC), and
     the 8580 (its own filter, possibly its own firmware build).
4. Bench the reduced filter on the board (core 1).
   - **First result (2026-12-17, `firmware/bench` target `filterbench`, 276 MHz):** 8 s of
     dist_gloria with "6581R4AR 3488 grue". The board's inputs and outputs are
     bit-identical to the PC's (hashes from `firmware/host/pfexport`).
     - Integer sqrt: 1643 CPU cycles per SID cycle (worst block 1666).
     - FPU sqrt (VSQRT plus a fix-up, the same results): 905 (worst 914).
     - The budget is 280, so the filter is **3.3x over**. With the voices (410 on core 0),
       the whole SID needs about 1315 cycles against 2 x 280 = 560: **2.3x over**.
     - Measured breakdown (FPU sqrt; the parameters changed at run time):
       - summer spread off: 732; mixer spread off: 767; both off: 599. So each spread
         costs about 150–170, and the rest (two integrator solves, the table lookups, the
         voice inputs) about 600.
       - Heaviest routing (all voices and EXT IN filtered, LP+BP+HP): 953.
     - Timed on core 0, with the voices buffered outside the timing. On core 1, with the
       voices running on core 0 at the same time, it should be about the same (not
       measured).
   - Audibility, screened on the PC (LSD vs the reference; the fixed filter at full rate
     is 0.0–0.3):
     - Mixer spread off: 0.6–2.0 on R4AR 3488 grue, so it stays. ("6581 average" has
       none.)
     - **The filter at a lower rate, with the voice inputs averaged** over the skipped
       cycles (refrender `--fixed-filter --fixed-div N --fixed-avg`; the capacitors'
       charge x N, the output held):
       - Half rate averaged: 0.0–0.4.
       - Third rate averaged: 0.1–0.5.
       - Half rate point-sampled: 0.2–0.8. Averaging cancels what would alias from
         around 492 kHz.
     - That makes the time per SID cycle about 905/N: half rate ~455, third ~300.
   - **The user's listening verdict (2026-12-17, a blind A/B page): "even the 1/3
     rate is pretty close".** So the rate is a parameter of the reference now:
     `rateDiv` in the parameter block (the capacitors' charge times it), and
     `pf6581_clock_avg` takes the voices summed over those cycles. The caller (core 0 on the
     board) does the summing and holds the output.
   - On the board at 1/3 rate (`pfexport ... 3`): 358 CPU cycles per SID cycle, worst block
     365; with the heaviest routing 374. Bit-identical to the PC. The budget is 280, so
     **1.3x over**. That includes the bench's per-cycle loop (summing, holding), about
     55 of it: 905 / 3 alone would be ~300.
   - Per filter step (what core 1 will do; the voices' summing moves to core 0), the
     budget at 1/3 rate is 3 x 280 = 840. Code work so far, all bit-identical (same hashes):
     | | cycles per step | heavy routing |
     |---|---|---|
     | start | 984 | 1033 |
     | the filter's code in scratch X (`PF_FAST`) and the sqrt's shift from CLZ | 958 | 993 |
     | the solve, the spreads and the sqrt inlined into the step | 888 | 916 |
     | -O3 for the filter | 832 | 848 |
     | the averaging's divisions as multiplications | 829 | 845 |
     | the parameter block's scalars first (short offsets) | 807 | 824 |
     | the sums and squares while the inputs are collected (no arrays or loops) | **750** | **751** |
     That is 89% of the budget: ~90 cycles per step left for the rest of core 1's work
     (reading the voice sums, the output).
   - **The voices now use the profile's DACs (2026-12-17).** Until now SidCore built the
     stock DAC tables (wave offset 0x380, saturation on), so the board's filter inputs were
     not the ones in the listening renders (R4AR 3488: WaveOffset 1513, no saturation).
     pfexport now exports residfp's oscillator and envelope DAC tables of the profile into
     pfparams.c (pfOscDAC, pfEnvDAC), SidCore::setVoiceDACs loads them, and pfexport
     compares every cycle's Q15 inputs: residfp with the profile vs SidCore, 0 of 7.86M
     differ. The board matches the host (input hash 75f0bfa8, output a23d858f). The Q15
     rounding is ties away from zero in both now (fixedfilter had lrintf).
   - **The voices on the board (timed in the filter bench): 462 CPU cycles per SID cycle**
     against 280 (-O3: 465 -> 462 with -O2 the same within 4%). Fast math won't help: the
     voices' float work is a few multiplies, and -ffast-math would only allow fused and
     reordered operations, which -ffp-contract=off prevents so that the board and the PC
     stay identical. The gain has to come from the structure:
     - keep exact what the C64 can see (accumulator, noise, envelope counter, sync,
       OSC3/ENV3), but advance it in batches between register writes: the envelope's
       LFSR as a count of cycles to the next match, the accumulator by k*freq with the
       bit 19/23 edges found in the batch;
     - approximate only the audio sum (the voices' fine detail gives first): integer DAC
       tables, the envelope DAC once per batch, the output path chosen per waveform.
     - Core 0's real budget is less than 280 (the bus, the hand-off to core 1, OSC3/ENV3):
       aim for about 200-220.
   - The whole SID is still over: voices 410 per SID cycle on core 0 (budget 280), plus
     the summing. **The voices are now the bigger problem.**
5. **Go/no-go:** it sounds acceptable, and it fits on core 1. If not, find out what would
   fix it (a lower rate, a simpler part) before any bus firmware.

## C. The PD-SID firmware

0. **First C64 test (2026-12-18): bus capture only, no sound** (`firmware/buscap`). The
   user: USB may stay connected while the PD-SID is in the C64. The board never drives a
   pin; it logs every SID access over USB in VICE's dump format, compared with VICE's dump
   of the same tune (`firmware/host/capcompare.py`). This tests the bus by itself.
1. The bus: our own PIO programs, with reads answered by PIO and DMA from a register file
   in RAM, so the CPU isn't involved.
2. The voices on core 0, rewritten to fit (batched clocking is fine where it can't be heard).
   - **Reads must be realistic (the user, 2026-12-18):** games use OSC3 (voice 3 on noise)
     and ENV3 as a random source, and some tunes read them. Not necessarily 1:1, but in
     the real chip's domain. So the reads are answered from the voices' current state
     (pvoice keeps OSC3/ENV3 exact every cycle), never from a batch running behind, and
     the write-only registers read as the fading bus value (SidCore's TTL).
   - **The pots (POT X/Y, $19/$1A; the user, 2026-12-17): they must be read.** They are on
     GPIO 28/29 (ADC-capable). Plan: time them like the real SID, with a PIO state
     machine per pot: discharge, release, count Φ2 cycles until the pin reads high. With
     PIO (almost no CPU time: one count per 512 cycles); measure
     the ADC (round-robin + DMA) as the alternative. Paddle mode (C64 / Atari) too.
3. The filter on core 1, and the PWM output.
4. Chip profiles. The 6581/8580 choice may simply be which firmware is flashed;
   switching at run time is only needed if both fit in one build without cost.
5. Compare on a real C64 against real chips, and against VICE with the same profile.

## The voices in flat C (2026-12-18)

- `firmware/core/pvoice.{h,c}`: residfp's WaveformGenerator and EnvelopeGenerator ported to
  C99, cycle for cycle.
  - The envelope's LFSR is kept as its position in its sequence (period 32767). That gives
    the same comparisons, and the cycles to the next match become a subtraction.
- `firmware/host/pvcheck`: pvoice against residfp (SidCore) every cycle, for all three
  voices: the accumulator, OSC, ENV3, the envelope counter and the Q15 output.
  - The 7 tune dumps (414M cycles) and 600M cycles of random writes are identical.
  - Four bugs planted in rare paths were all caught. Two needed about 200M cycles to show
    up, so run long fuzzes.
- **On the board** (filter bench; the inputs match the host):
  - The flat voices take 443 CPU cycles per SID cycle against residfp's 478: hardly
    faster.
  - pv_clock alone: 368. Per part, with all three voices: waveform clock 123, envelope
    clock 153, output 108-195. Even with the waveform off, 299.
  - The M33 here runs about 1.1 cycles per instruction (ALU work, loads and stores, code
    in SRAM, scratch or flash alike; a taken branch costs 2). So it is the instruction
    count: per cycle, every voice reloads and stores its state, and the common path sits
    behind a jump.
  - Running from flash (the code bus) changed nothing (372).
- **pv_clock3: 3 cycles at once** (done).
  - Each voice's oscillator and each envelope takes a fast path (state in registers) when
    nothing rare can happen in those cycles; otherwise the exact per-cycle code.
  - The fast path is valid for a known number of cycles: until bit 19 rises (a noise
    shift), the next LFSR match, a floating-DAC fade, or the test bit's shift-register
    reset. That is computed after a write or an exact batch, and counted down.
  - Global exact batches: sync within 3 cycles, the 8580, or voice 0's ring modulation
    from a combined-saw voice 2.
  - Batches are split at writes, so the writes stay cycle-exact. The outputs are identical
    every cycle and the state after each batch: `pvcheck -b`, 7 dumps and 1.2G fuzz cycles
    (a real bug was found and fixed this way).
  - The fast share of the voice parts: 79-97% on the tunes, about 67% on the fuzz.
- **On the board: 166 CPU cycles per SID cycle on the tune** (gloria), against 364 for the
  per-cycle code and 478 for residfp. Fixed waveforms: plain 161, pulse+saw 223 (the
  pulldown path), waveform 0: 106.
  - Measured per call, so the cost is the fast path itself (load-use stalls and taken
    branches: about 1.5-1.8 cycles per instruction in practice).
- **Next:** the hand-off to core 1 (the waveform DAC sums per batch, integer), then the
  whole loop with the bus.

## The first sound firmware (`firmware/picosid`, 2026-12-18, not yet run)

- **Core 0** (interrupts off): one PIO word per Φ2 cycle (as buscap). Writes are applied at
  their cycle, and the voices run 3 cycles at a time (pv_clock3; single cycles around
  writes). 3-cycle frames (the Q15 sums and the envelopes) and the filter writes go to
  core 1 through a ring in RAM.
- **Core 1:** the filter per frame, PWM on GPIO 26 at the filter's rate (276 MHz / 840),
  USB.
- **Reads are not answered yet.**
- **Self-test (key t):** core 0 takes its words from the test dump instead of the PIO, at
  full speed. The filter's outputs per step must hash to the host's (FB_STEP_HASH from
  pfexport), and the speed shows the margin over a C64.
- **The first flash hung USB:** the board never enumerated, and the BOOT button is needed
  to recover.
  - The cause: the SDK's USB background task runs from the default alarm pool's timer
    interrupt, which is on core 0, and core 0's interrupts are off in the bus loop.
  - Fixed: PICO_STDIO_USB_ENABLE_IRQ_BACKGROUND_TASK=0, and core 1 calls tud_task()
    itself.
  - A safety net for development: if USB isn't mounted 20 s after boot, the firmware
    reboots into BOOTSEL (PICOSID_BOOTSEL_FALLBACK; turn it off for a C64 without USB).
- **Scratch X:** the filter's code and core 1's default stack don't fit together, so core
  1 has its own stack in main RAM (PICO_CORE1_STACK_SIZE=0).

## A review (2026-12-18): plan for the voices, size and models

Estimates, not measurements (one compiled prototype, instruction count only).

- **Voices:** a flat integer C rewrite, still per cycle: 462 -> about 160-190.
  - The envelope as an event machine: the LFSR kept as its index in the sequence, so the
    next match is (target - idx) mod 32767. This keeps the ADSR delay bug exactly. About 5
    cycles instead of 119.
  - Integer DACs; the rare cases (test bit, waveform 0, noise writeback, shift phases) in a
    slow path.
  - Batching N=3 is the reserve, not the first step: OSC3/ENV3 reads need the state
    current every cycle.
- **The hand-off:** core 0 passes the waveform DAC sums and the envelopes; core 1 applies
  envK[env] and the DC (folds the averaging). This replaces the Q15 reference, so it needs
  one re-screen.
- **Acceptance:** a host fuzz test of random writes, residfp vs the flat code, every cycle
  (outputs, counters, OSC3, ENV3), 100M+ cycles.
- **Size:**
  - Only OpampGain (21 distinct values in 25 profiles) drives the 165 KB of op-amp
    tables, so they can't be shared between profiles.
  - So: the profiles as their ~35 numbers in flash, and the tables built on the board
    (one builder source for the host and the board; double first, about 1-2 s, then
    faster if needed).
  - The VCR tables, voice DC and DACs are shared or simple forms.
- **Models:** one image is possible once the tables are built on the board (one ~185 KB
  arena; pfilter8580 is cheaper).
  - Waveform tables per model are generated at build time.
  - Selection: USB first, then our own commands on $1D-$1F.
  - The PD-SID's own 'P','D' detect: answered since 2026-12-19 (the U64 shows "PDsid";
    config-protocol.md); its updater may take us for a PD-SID but can't flash us.
  - GPIO 9 jumper as the boot default; the config in our own flash sector with a CRC.
  - Switching: a short mute ramp while core 1 builds.
- **Flagged:**
  - The 750-cycle filter step was timed with one core: measure with both live and the
    SRAM banks split.
  - USB interrupts must stay off the bus loop.
  - The scratch X size (core 1's stack).

## The integer hand-off (2026-12-18, host-checked, not yet on the board)

- **Core 0 adds integers only:** per cycle and voice, `oscQ[w]` (round(oscDAC x 32768)),
  summed over the frame. No floats, no envelope.
- **Core 1 applies the envelope once per frame,** folded into the voice multiply it
  already did: `kE[env] = envDAC[env] x k / rateDiv`, `(wsum x kE + dc) >> 27`
  (`pf6581_clock_sum`, `pf6581_set_env_dac`). The averaging division is gone too.
- **Frames of any length:** `frameLen` = the profile's rateDiv (6 = two pv_clock3). The PWM
  wrap follows (280 x rateDiv - 1).
- **Checked with pipecheck** (`firmware/host/pipecheck.cpp`, run in `picosid/gen`):
  - The float pipe (`VoicePipe<Sink, true>`) still gives the bench's step hash exactly
    (rates 3 and 6).
  - The integer pipe vs the float pipe: 0.08 dB LSD at 1/3, 0.13 at 1/6 (the error 47-51 dB
    below the signal; the differences are rounding and the envelope stepping inside a
    frame, then the filter's state drifting). Inaudible: the fixed filter vs residfp is
    0.0-0.3.
  - It writes `gen/pipe_expected.h` (PIPE_STEPS, PIPE_STEP_HASH) for the board's self-test.
- **Saving on core 0:** not measured yet (no board). Per frame, the 9 float conversions
  (2 loads, 2 multiplies, rounding, convert) become 9 load-adds; expected ~20 CPU cycles
  per SID cycle.

## Core 0's bus loop: batching fixed, packed bus words (2026-12-18, host-checked)

- **A batching bug, found in review:** batches start from the last write, frames run
  on absolute cycles, and a batch had to fit in its frame. After a write off a frame
  boundary every batch fell back to single cycles: only **35%** of the cycles went
  through pv_clock3 (the bench's 166 per SID cycle came from its own batching, not the
  firmware's). Now a batch may cross a frame's end: **99.9%** (rates 3 and 6), the same
  hashes.
- **Packed bus words** (`core/buspio.h`): the PIO counts the idle cycles itself and pushes
  one word per SID access (with 31 - the idle cycles before it in bits 26-31) or per 32
  idle cycles (63 there). Core 0 reads ~32 words per 1000 SID cycles instead of 1000: the
  per-cycle FIFO read, /CS test and counting are gone. The idle cycles are clocked 3 at a
  time (`VoicePipe::idle`, `packed`).
- **Checked on the PC:**
  - pipecheck: the dump fed as packed words gives the same hash as per-cycle words.
  - `firmware/host/piosim.py` runs the program's real instruction words (piodump builds
    them with the SDK's encoders and a `pico.h` stub) on a simulated bus, PIO cycle by PIO
    cycle: Φ2 at 985248 Hz, /CS and data valid only late in the high phase, junk before,
    2-cycle input synchronizers. Over 3M dump cycles and 1.5M random ones (reads,
    back-to-back accesses, idle runs of 31-34 and 63-65, /RES) the words equal the rule
    and the C encoder (`packDump`).
- The self-test feeds packed words too, so it runs the bus path's decoding.
- **The load per dump** (`pipecheck <dumps>`: the integer pipe on packed words; batched =
  cycles by pv_clock3, fast = pv_clock3's fast voice parts):

  | dump | writes per 1000 cycles | batched | fast |
  |------|------|---------|------|
  | bmx | 1.27 | 99.90% | 79.0% |
  | digi_skate ($D418 samples) | 4.54 | 99.45% | 90.6% |
  | dist_gloria | 1.34 | 99.94% | 93.4% |
  | filter_4mat | 0.71 | 99.99% | 96.4% |
  | r1_wizball | 2.08 | 99.83% | 95.4% |
  | r4_barbarian | 2.48 | 99.52% | 96.9% |
  | r8580_narzod (as a 6581) | 1.22 | 99.97% | 87.5% |
  | fstress (noise, routing) | 0.35 | 99.95% | 66.9% |
- buscap (the C64 capture test) keeps the per-cycle program.

## A lower filter rate? (screened 2026-12-18)

The fixed filter on the voices averaged over N cycles (refrender `--fixed-filter --fixed-div
N --fixed-avg`), LSD in dB vs residfp-grue (lower = closer), 7 tunes, R4AR 3488 and the
16-chip average:

| N | rate | LSD | core 1 (at 740 cycles per step) |
|---|------|-----|------|
| 3 | 328 kHz | 0.1-0.4 | ~88% (now) |
| 4 | 246 kHz | 0.1-0.5 | ~66% |
| 5 | 197 kHz | 0.1-0.6 | ~53% |
| 6 | 164 kHz | 0.2-0.7 | ~44% |
| 8 | 123 kHz | 0.4-1.0; **barbarian 1.5-3.8, +1.7 dB** | ~33% |
| 10 | 98 kHz | 0.5-1.2; **barbarian 5-9, +4 to +7.5 dB** (unstable) | ~26% |

- residfp itself at 1/4 rate (`--filter-div 4`, point-sampled): 0.5-1.4.
- **A CIC2 input lowpass** (`--fixed-cic`, a triangle over 2N cycles) doesn't help: same or
  worse LSD (its passband droop). The error at low rates is the filter's step, not
  aliasing.
- **Rate 8 and 10 break** on barbarian (high cutoff with resonance: the explicit step goes
  unstable).
- **All 24 6581 profiles** at rates 3-6, on barbarian and a stress dump
  (`firmware/host/fstress.py`: all voices routed, resonance 15, cutoff swept to 2047 and
  held with gate pulses, for LP, BP and HP), output in `out/sweep`:
  - Rates 3 and 4: every profile holds (level within 0.0 dB; LSD up to 0.7 / 1.0 on the
    stress dump, where the reference itself is extreme).
  - **Rate 5 fails on 3 profiles, rate 6 on 5** (R3 0686 grue, R3 4885 Trurl, 1185 grue,
    3284 grue, ...): +2 to +11 dB, the filter running away. The bright chips break first.
  - So **1/4 is the lowest rate for every profile** (one step of margin). Any new profile
    has to pass this sweep at the firmware's rate.
- **A listening page** (1/3 vs 1/4 blind, the full
  model as reference; R4AR 3488 and R3 4885 Trurl; gloria, 4mat, wizball, barbarian, digi
  skate; 45 s). An earlier 1/3 vs 1/6 page was taken down before the user listened (1/6
  breaks on R3 4885 Trurl). At 1/4: core 1 ~66%, PWM wrap 1120 (10.1 bits).
- **The user's verdict (2026-12-18): "1/4 is good enough already". The firmware runs at
  1/4** (gen/ regenerated: `pfexport <gloria> 8 "6581R4AR 3488 grue" picosid/gen 4`, then
  pipecheck; PIPE_STEPS 1965939, hash 2de19aa8). The profile builds follow the reference's
  rate. 1/3 is the same commands with 3.
- Going lower would need a better integrator step (e.g. two substeps at high cutoff),
  and the worst case would cost about what 1/4 costs: not worth it now.

## Profiles, the 8580 and $D418 samples (design, 2026-12-18)

**One firmware for both chips.** The chip type is part of the profile; a profile switch
can change the chip. Only the active profile's tables are in RAM, built on the board from
the profile's numbers (at power-on, from the saved profile number; on a switch).

- **Saving:** only the profile number and the sample loudness. One erased 4 KB flash sector, each save writes the
  next free byte (no erase, well under 1 ms); boot reads the last one. The sector is erased
  when full, at boot.
- **Switching while playing:** core 0 (bus, voices) isn't involved. Core 1 builds the new
  tables in its spare time and swaps between two filter steps; a short ramp hides the DC
  step. At a lower filter rate: both filters for ~10 ms with a crossfade (no click).
- **The C64's /RES:** the tables stay; only the filter state resets.
- **Config from the C64:** writes to $D41D-$D41F (unused on a real SID). A key sequence of
  a few bytes to $D41F unlocks; then a command and a value. Our own key, not the PD-SID's
  'P','D'. Commands: profile, save as default, sample loudness (below), later the filter rate.
  Reading back the ID and the active profile needs the read support. The same commands
  over USB.
- **Config tools are another project (user, 2026-12-18):** a C64 .prg and a 1541
  Ultimate / U64 menu. This project gives them a stable, documented protocol
  (`docs/config-protocol.md`, written with the config registers): the unlock, the
  commands and value ranges, the readback and how to detect this firmware.

**Paddles and POT calibration (user, 2026-12-18):** Atari paddles (1 MΩ) are easy to get,
Commodore ones (470-500 kΩ) aren't. On a real SID a 1 MΩ paddle reaches 255 at about half
rotation.

- **Measuring:** PIO timing as the real SID (256 cycles discharge, then count until the
  capacitor charges, every 512 cycles).
- **POT modes per axis (config):**
  1. **As a SID (default):** the exact 512-cycle rhythm and the raw count. The 1351 mouse
     (it answers in time with the discharge pulse: no ADC), extra fire buttons on the POT
     lines and Commodore paddles need this.
  2. **Paddles, calibrated:** a longer window (1 MΩ doesn't saturate), the raw value
     scaled from the calibrated min/max to 0-255. Games read ~50 times a second, so the
     window doesn't matter to them.
  3. **Presets:** Commodore 470k, Atari 1M, custom.
- **Calibration by the .prg:** a config command puts POTX/POTY in raw mode (16-bit,
  unscaled; needs the read support); the user turns each paddle to both ends; the tool
  writes min/max back. Saved with the profile and the sample loudness (a ~12-byte record
  in the same flash log).
- **Limit:** one POTX/POTY pair, shared by both control ports through the CIA's switch:
  the mode applies to the selected port. Paddles in one port and a mouse in the other
  need "as a SID".
- **Test hardware:** the user has Commodore paddles (500 kΩ): the reference for "as a SID",
  and a test of the calibration path. A 1 MΩ pot from POT to +5 V stands in for Atari.
- **Hardware, to check on the board:** discharging needs GPIO 28/29 to pull the lines low;
  these are ADC pins, not 5 V tolerant, so the PD-SID has a network in between. Check with
  buscap whether the lines can be driven low and what they charge to.

**Implemented (2026-12-18, host-checked; on the board not yet run):**

- `docs/config-protocol.md` (the contract), `core/sidconfig.{h,c}` (the protocol),
  `core/settingslog.{h,c}` (the flash log: one record per 256-byte page with a CRC, last
  valid wins, 16 saves per sector, erased when full or at power-on).
- `host/configcheck`: the protocol cases (lock after each command, clear loops, key
  restarts), the 7 dumps (none writes $D41D-$D41F at all), 200M random writes to
  $D41D-$D41F (no command ran), the log on a simulated flash (power loss mid-save keeps
  the previous settings).
- Firmware: core 0 runs the protocol on writes to $D41D-$D41F and passes a completed
  command to core 1 with a copy of the settings; core 1 prints it and saves on $02. The
  settings are loaded at power-on (the flash's second-to-last sector, 2 MB - 8 KB). USB
  key `i` prints them. Only one profile is built in, and the sample loudness and POT
  settings aren't used yet.
- The last sector (2 MB - 4 KB) is never touched, so restoring the original firmware
  finds its own settings as they were.

**The 8580 profiles: residfp-grue's own** (`residfp/src/chip_profiles_8580.inc`): four
numbers each, fitted to recordings of five real 8580R5s.

- FilterCurve, Resonance.
- SwitchDC (`routeDC`): the mixer's DC step per voice routed into the filter (the thump
  when a voice is switched in or out).
- SampleLevel (`volumeDC`): output DC per volume step, so $D418 samples play as loud as on
  that chip: 19-26 dB below a voice on the measured chips (reSIDfp's own: -13 dB). In
  `Filter.h` it is one multiply-add after the volume table:
  `out = volume[mixer[Vmix]] + volumeDC * vol`.

**$D418 samples on the 8580** (the 6581 plays them through its large voice DC, already in
its profiles):

1. **As the real chip, by default:** the profile's SampleLevel. Samples are audible but
   quiet, as on the measured chips.
2. **Sample loudness, a config variable (user, 2026-12-18):** the DC per volume step after
   the volume table (`volumeDC`), set in dB below a voice; one value means "as the chip"
   (the profile's SampleLevel). From 0 (off) up to about a 6581's loudness. Changes take
   effect at the next step (no table rebuild), ramped over a few ms (no DC click). Saved
   with the profile number (two bytes per log entry). Works on the 6581 too (an added DC
   per volume step on top of its voice DC: louder or softer samples; default 0 = as the
   chip). This replaces an EXT IN boost: the only difference would be tunes that route EXT
   IN through the filter.
3. **Timing:** $D418 writes count at their exact cycle, not at the next filter step. In a
   step with a $D418 write, the output is the time-weighted mix of the old and the new
   volume (the volume table comes after the mixer, so this is one extra table lookup, and
   only in those steps). Core 0 already knows the write's cycle in the frame; the ring
   entry carries it. This matters more if the filter rate goes down (~100 kHz: up to 10
   cycles late otherwise, audible as noise on 16-22 kHz samples).
4. **Output resolution:** at -26 dB a sample spans ~1/20 of the PWM range (~40 steps at
   the current wrap, more at a lower filter rate): enough for 4-bit samples.
5. **Mahoney-style 8-bit samples** (volume plus filter settings, calibrated per chip type)
   depend on the mixer and filter nonlinearity: they play as residfp-grue plays them.

**The 8580 (2026-12-18): done on the PC, wired into the firmware, not yet on the board**
(the board was offline: a boot crash, see below).

- **Voices:** pv_clock3's fast path takes the 8580 too (its tri/saw OSC3 pipeline in both
  fast branches). `pvcheck -8`: the 7 dumps and 60M fuzz cycles identical to residfp's 8580;
  the 6581 still identical. On the board: not yet measured (the gate: core 0 near the
  6581's ~248 CPU cycles per SID cycle, budget 280). bd61fdf touched the 6581's common fast
  branch too: 't' must still read ~248 and MATCH.
- **pfilter8580** (`core/pfilter8580.{h,c}`): Filter8580 with the 6581 port's 1K tables,
  integer only, with every 8580 term: the switch DC, the sample level, unrouted excess,
  routed-through, the routed-only ~5 Hz leak (its low-pass per step at the step rate). Its
  input is core 1's integer hand-off (waveform sums without the envelope: the excess and the
  leak need the waveform alone). `refrender --fixed-filter/--fixed-check` take the 8580.
  Against the full model, all 11 profiles: full rate nulls 66-69 dB (LSD <= 0.1 dB); at 1/4
  LSD 0.2-0.3 dB (fstress, narzod; the 6581's was 0.65-0.92 on fstress). A $D418 digi
  (`out/dumps_stress/digi8580.dump`): level within 0.0 dB, null 50-58 dB. One step from the
  same state (--fixed-check): Vhp/Vbp/Vlp within 4/2/2, output within 21 (16-bit units).
- **Profiles on the board** (`pf_build_profile8580`): a FilterModelConfig8580 of its own
  per build (the chip's resonance built in; no shared instance for another profile's
  tables to overwrite), its tables straight into the block, a Filter8580 on it for the
  curve, switch DC and sample level, `SID::voiceDACs8580`. 83K table entries (~1.2 s on
  the board, as a 6581's), 6 KB heap. `pfbuild -8` (sampled) and `pfref8580` (the full
  model's SID with the profile applied) byte-identical for all 11 (`pfcompare.py --8580`).
- **Numbering:** profiles 25-35 are the 8580s (docs/config-protocol.md), pinned in
  `pfprofile`: the first 25 6581s, the 8580s, then any later 6581s.
- **Firmware:** one arena for either block (a union; the 8580's is the smaller), core 1
  runs the active chip's filter; a switch to the other chip swaps the voices' model
  (`pv_set_model`), pulldowns, the bus TTL and the fake OSC3's model at core 0's table
  swap; the identify answers '8'.
- **Self-test:** 't' tests the active chip: a 6581 profile on the PC's reference profile
  (as before), an 8580 profile on itself, against `gen/pipe8580_expected.h` (pipecheck
  --8580: every 8580 profile's steps and hash through the integer pipe with 8580 voices,
  from the pfbuild -8 blocks). The test's pulldowns are made on 't' and dropped after
  (every 6581 profile's are the same AVERAGE table, an 8580's its own): only the active
  profile's 40 KB stay resident. A resident 8580 table plus a 6581 build (+43 KB) would
  not fit the 139 KB heap.
- **On the board, to do:** 't' on a 6581 profile (~248, MATCH) and an 8580 one (MATCH,
  core 0's figure); 'i' heap figures before and after 6581 -> 8580 -> 6581 switches (the
  core 1 8580 filter's state took 2 KB of heap); sidtype says 8580, identify '8'; a
  switch while playing. Then renders for the listening session.
- **Tests left:** the sample level against each profile's comment (the port matches the
  model's level; the model's against the chips is residfp-grue's); $D418 sample tunes for
  listening against VICE-gsync with the same profile.

## Reads: the register file (2026-12-18, on the board)

- `core/sidregs.h`: what the 32 registers read as, kept in a 32-byte array that a PIO + DMA
  read path can serve directly. $19/$1A are the POTs, $1B/$1C are OSC3/ENV3, and every other
  register is the bus value. The bus value fades to 0 after 0x1D00 cycles (6581) or 0xA2000
  (8580), and reading a write-only register halves the time left (as residfp).
- Core 0 applies a read's effects after it was served, ages the file by each word's idle
  cycles, and stores voice 3 after each batch.
- `host/regcheck`: 413,000 random writes, reads and idle gaps (some right at the fade
  time), on both chips, aged in 32-cycle pieces as the packed words come. Every read matches
  SidCore::read.
- **On the board (2026-12-18): reads work.** PIO1's reader (core/readpio.h) answers without
  the CPU: ~110 ns into Φ2 high it pushes the address of the register's entry in a table of
  32 byte pointers, three chained DMA channels bring the byte to its TX FIFO, and it drives
  D0-D7 until ~60 ns after Φ2 falls. The table points $19-$1C into the file and the rest at
  one bus-value byte, which PIO2's write watcher stores by DMA on every write (~0.4 us).
  Core 0 only fades it (if no newer write came) and sets it on reads of $19-$1C.
- Why the watcher: core 0 runs up to ~30 us behind the bus (a word for 32 idle cycles takes
  ~29 us to clock), so a bus value set by core 0 read back as the old one up to ~27 cycles
  after a write. Now it's right from the next cycle on (`tools/lagtest`: write, read after
  16-330 cycles, all 64 right).
- `tools/readtest.asm` on the U64: the bus value $A5 at once, $00 after ~10000 cycles; OSC3
  rising on a sawtooth and random on noise; ENV3 rising in the attack and falling in the
  6581's exponential steps in the release. POTX/POTY read $FF (not measured yet).
- **Still stale: voice 3 right after a write** (OSC3/ENV3 as of core 0's last word, up to
  ~30 us behind): the first OSC3 read 6 cycles after a control write showed the old
  waveform. Detection routines that read $D41B a few cycles after writing $D412 will see
  that. Music use is fine.
- Cost: core 0 +0.6% at idle; gloria peaks at 95% (was ~93%), no drops.
- **The U64 setting:** with both sockets at $D400 the U64 takes reads from its socket 1, and
  the board answers as socket 2 there. For the tests, socket 1 was set to Unmapped (over
  REST, not saved): the board then gets the reads.
- Still to do: the POTs ($19/$1A).
- **Identify (2026-12-18), the user's way:** like the PD-SID's 'P','D', with "PICOSID"
  written to $D41D; $D41D-$D41F then read 'P', the model ('6'/'8') and the protocol version
  until the next write (`SidRegs::showId`: core 0 points the read table there; the next
  write points it back). See docs/config-protocol.md. `tools/idtest.asm` on the U64: the
  answer on the first polled read; read at once, one run of two still had the bus value in
  $D41D (core 0's lag: the protocol says poll up to 2 ms); gone after the next write; the
  PD-SID's 'P','D' gets the bus value ('D'), never 'S'. (64tass assembles 'D' as PETSCII
  $C4: use hex for ASCII in the tests.)
- **SID model detection by ordinary software fails on the board** (`tools/sidtype.asm`):
  the 1541 Ultimate player's detectSidModel (Wilfred Bos: $D412 = $48 test bit, $D40F = $48,
  $D412 = $24, OSC3 read 4 cycles later: 1 = 6581, 0 = 8580; a second read 10 cycles later
  must be 3) says "unknown" all 8 times; OSC3 read 4-34 cycles after the write is unrelated
  to it (the voice 3 lag above). The user wants software to tell 6581 from 8580; their call
  (2026-12-18): "just fake it". **Done, faked:**
  - Detection routines start voice 3 from the test bit; from its release OSC3 depends only on
    the registers and the cycles since (`core/fake3.h`: residfp's values, the 8580's tri/saw
    a cycle late; not noise, sync or ring). `host/fakecheck`: equal to the voice code in
    142K random releases a model, 64 cycles each (from cycle 2: a 6502 can't read earlier).
  - A second SM on PIO2 runs the write watcher's program (now pushing A0-A4 too, from
    GPIO 21-25) and gives core 1 every write in an interrupt (priority 0). On a release
    it points the read table's $1B at its own byte and follows Φ2 for 128 cycles,
    putting each cycle's value in while Φ2 is low; a write meanwhile ends it.
  - On the U64 (`tools/sidtype.asm`): the Ultimate player's detectSidModel says 6581 all 8
    times (reads 1 and 3); OSC3 4-34 cycles after the write exactly a 6581's. Gloria: no
    resyncs (the fake ran 29 times: the tune releases voice 3's test bit too); self-test MATCH.
  - The read table's entries are volatile now: without, the compiler dropped the store that
    pointed $1B at the fake (nothing in C reads the table in between).
  - The model follows the active profile's chip (`fakeIs6581`, set by buildProfile).

## Switching profiles on the board: measured (2026-12-18), not decided

A profile's parameter block is 185 KB, plus 17 KB of voice DACs. The 25 6581 profiles
(pfexport at 1/3, every profile) share little:

| tables | per profile | distinct of 25 | all, zlib of the deltas |
|---|---|---|---|
| summer, mixer, resonance, volume, opampRev (op-amp solves) | 166 KB | 22-25 | ~420 KB |
| oscDAC, fcDac, vcrVg, vcrIds, voice/mix DC, envDAC (closed forms) | 34 KB | 1-25 | ~320 KB |

A plain second-order-delta Rice code does much worse (1.9 MB for the op-amp tables). zlib
gains from repeats, not from smoothness.

Two ways, both "save the profile number, build at power-on":

1. **Stored:** the op-amp tables of every profile in flash, zlib-compressed (~420 KB; the
   flash has ~1.4 MB free). An inflate on the board (a small zlib-licensed one, such as tinf).
   The closed-form tables are computed on the board from a few parameters. Bit-exact to
   the PC model, quick to boot. Profiles are fixed at build time.
2. **Solved on the board:** a reduced builder that solves only the sampled entries (every
   64th: ~82K Newton solves, about 0.2 s in single-precision float), from the profile's
   parameters. New profiles or tweaks need no reflash, but the results are off by an LSB
   here and there against the PC (float, and each solve starts from a different place),
   and it means porting residfp's profile setup.

**Decided (the user, 2026-12-18): 2, compute the profile in use at power-on** (and on a
profile switch).
- **The builder (host-checked):** our residfp copy has a RESIDFP_SAMPLED mode
  (`residfp/src/Sampled.h`). The same code and the same profile setters build only the
  table entries the fixed filter uses: every 64th, plus each segment's last. There are no
  threads, and the tables only residfp's own filter uses aren't built.
  `core/picosidexport.h` turns it into the parameter block, for the PC tools and the board
  alike.
- `host/pfbuild` + `host/pfcompare.py`: all 25 6581 profiles, sampled against pfexport's
  full builds: **every table and the voice DACs are identical**. Newton converges to
  1e-8 V, so the different start points never flip a rounding. A negative test (profiles
  shifted by one) shows the comparison does find differences. About 9 ms per profile on
  the PC, in double. The board's time is still to be measured.
- **On the board (built, not yet run):** the `pfbuild` library is residfp's filter code in
  RESIDFP_SAMPLED mode, running from flash: `picosid/ld/section_copy_to_ram_rodata.incl`
  keeps `libpfbuild.a`'s code and constants out of RAM. The reference (gen/pfparams.c,
  "6581R4AR 3488 grue") also stays in flash.
  - At power-on: the saved profile (default: the reference, number 13) is built into RAM.
    `i` prints the build time, and for the reference profile whether the build is
    identical to the PC's. That's the first check, since the board's double math library
    isn't mingw's. `i` also prints the heap.
  - The self-test runs on the reference profile, then goes back to the one in use.
  - A switch: core 1 builds while core 0 goes on (frames dropped, then a resync). The
    watchdog is stretched to 10 s meanwhile, and core 0 then takes the new voice DACs and
    pulldowns (`VoicePipe::setTables`, `pv_set_pulldowns`).
  - Measured on the PC (pfbuild): a build made 187K table entries, about twice the
    minimum: the constructor built the op-amp tables, then OpampGain rebuilt them all and
    SummerShift the summer again. Now (2026-12-18) `FilterModelConfig6581::deferTables`
    holds them back while the profile is applied, and `buildTables()` makes them once:
    85K entries, all 25 builds byte-identical to before. The heap peaks at 43 KB. All 25 profiles use AVERAGE combined waveforms,
    so one pulldown set serves them all.
  - During a switch, a progress hook (residfp `sampledProgress`, every 1024 entries) feeds
    the watchdog and USB: the 2 s watchdog stays. The USB fallback counts from core 1's
    start (after the power-on build). Core 0 takes the new voice tables 256 entries per
    loop pass.
  - The self-test runs on the board's own build when the reference profile is in use.
    `d` dumps the built block (host/pfdump.py, then pfcompare.py).
  - `build-reference/` (`-DPICOSID_BUILD_PROFILES=OFF`): the fallback firmware, the PC's
    profile only.
  - RAM: 74 KB code, 9 KB data, 266 KB bss (the 185 KB parameter block among it), about
    177 KB of heap. In use: the wave table (32 KB), a pulldown set (40 KB) per combined-
    waveform strength in use, ~45 KB during a build. Unused pulldown sets are freed after
    a switch. A terminate handler of our own keeps libstdc++'s demangler (30 KB) out of RAM.
- A switch while playing: one RAM copy of the tables, so core 1 stops the filter while it
  rebuilds. Core 0 keeps going and the ring drops frames, then resyncs $15-$18: a short
  silence, as long as the build (this replaces the earlier "keeps playing").

## On the board: first run (2026-12-18)

- **Why USB never came up:** `stdio_init_all()` ran on core 1, and `stdio_usb_init()` works
  only on the core of the default alarm pool (core 0). Elsewhere it fails an assert
  (compiled out) and returns false before `tusb_init()`. Fixed: main() starts USB on core 0
  just before core 1 starts and turns the USB interrupt off there; core 1 turns it on and
  calls `tud_task()` (the SDK's background task is off). The console comes up 2.6 s after
  the UF2 copy.
- **Profile 13 built on the board: identical to the PC's build, in 2663 ms** (the PC: 8 ms;
  the build is double-precision, in software on the M33). Heap after it: 75 KB in use,
  48 KB free in the arena. 2.7 s at power-on and on a switch. **Now 1236 ms** (the tables
  built once, see the switching section); a switch 13 -> 20 -> 13 over the config protocol:
  1.26 s each, 13 still identical to the PC's build.
- **Self-test: MATCH** (1965939 steps, hash 2de19aa8, at 1/4). Speed 1,164,722 SID cycles/s,
  118% of a PAL C64. **Core 0: 237 CPU cycles per SID cycle (budget 280, 85%)**: more than
  the estimate (~190). Core 1 kept up at that speed (ring max ~11, no waits), so its load is
  under 85%.
- **In the U64-II (socket 1, $D400), gloria by the U64's SID player:**
  - buscap vs VICE's dump (`capcompare.py`): all 79280 writes agree in register and value,
    0 lost, 0 PIO stalls; 89% of the cycle deltas exact, the rest +-43/85/128 cycles (the
    VIC's badlines: the U64's player shows a screen, vsid doesn't).
  - picosid: sound, 246,313 frames/s (Φ2 / 4), dropped 0, core 1 keeps up (ring max ~10).
    But **PIO stalls 1-10 a second**: the joined RX FIFO (8 words) overflowed during the
    player's write bursts (a word every 7-24 cycles) while core 0 was a few writes behind.
    **Fixed: a DMA channel copies the words into a 1024-word ring** (endless transfer, the
    write address wrapping at 4 KB); core 0 reads the ring. Now 0 stalls, the most core 0
    fell behind: ~160 words. Self-test still MATCH.

## Gloria "goes wrong after the intro": the output timing (2026-12-18)

- **Tools:** `firmware/tools/dump2prg.py` makes a C64 program (`dumpplay.asm`, 64tass) that
  plays a register dump from a given second, all voices or some (`--voices 13`), timed to the
  raster line (~17000 writes, ~13 s of gloria). On the U64 (`/v1/runners:run_prg`) it gives a
  repeatable start from reset. The board's access log ('w') records the writes as they
  arrived; `pipecheck --render` renders those on the PC as the reference.
- **The model is right on the board:** the self-test from gloria 31-36 s (ring mod, sync,
  low-pass, noise): MATCH. The board's digital output ('o') against the PC render of the same
  writes: correlation 0.9997. (Profile 13 has no combined-waveform setting: AVERAGE, the same
  pulldowns as the self-test.)
- **The fault was the output:** core 1 set the PWM level as each frame was done, and its
  work comes in bunches (64 frames in 62836-77786 CPU cycles, against 71719; catch-ups of
  ~2 ms after USB). Harmless for a soft tone, ruinous for noise and hard sync: the board's
  sound against the PC render (50 ms windows, gloria from 37 s) had a median correlation of
  0.53-0.73.
- **Fixed: a paced output.** Core 1 writes the levels into a 2048-entry ring; a DMA paced by
  the PWM's wrap puts one per period into the compare register. The PWM period is the bus's
  own (CPU cycles per frame, measured each second: 1120.52 on PAL), its fraction dithered
  between two TOP values, plus a slow trim (at most 0.5%) holding the ring half full (~4 ms).
  An underrun (core 1 stalled >4 ms, or no Φ2 during a reset) fills ahead with the last level.
  After: median correlation 0.94-0.99 through the whole segment. (A first version trimmed TOP
  by the raw fill and wobbled the pitch by ~1%: the fill seen at the end of a pass jumps by
  hundreds of frames.)
- **Also fixed:** a hard fault at the end of every self-test: the SDK's printf misread the
  arguments after a `%llu` and faulted on the `%s` (now 32-bit counts). A fault now leaves
  its PC/LR/CFSR in the watchdog's scratch registers ('i' prints them). The SDK's malloc
  panicked when both logs didn't fit (PICO_MALLOC_PANIC=0 now; the access log ring is 16 KB).
  Core 1's stack is painted: at most ~1 KB of 8 KB used.
- **Then, in gloria's busy part (from ~36 s), resyncs without any logging:** core 0 (busy
  ~92%) falls behind the bus by up to ~200 words and catches up, so frames reach core 1
  unevenly, and the per-second period measurement wobbled (+-0.2%) with them. Now the
  period is a long average (each second moves it 1/16; seconds >0.5% off are left out; 4 in
  a row: a new clock), and the ring is 4096 entries (~8 ms when half full). Gloria, Vendetta
  and Ode: no resyncs during play.
- **The board against the PC, same model (a listening page):**
  each tune twice from reset by the U64's SID player, once with the access log (the writes,
  rendered on the PC), once without (the recording). Correlation in 50 ms windows over 40 s,
  median: Gloria 0.984, Vendetta 0.994, Ode to C64 0.987.
  **The user's verdict (2026-12-18): "it sounds very good".**
- **The profiles synced with the VICE fork (2026-12-18):** chip_profiles_6581.inc and
  _8580.inc copied from svn-mirror (ChipProfiles.cpp was the same). Two 6581 profiles
  changed: 0 is now "6581 average (22 chips)" (was 16) and 15 "6581R4AR 5286 Trurl" is
  refitted; pfbuild: the other 23 byte-identical. Both pass the rate sweep (fstress and
  barbarian, the fixed filter averaged vs the full model): level within 0.02 dB, LSD at 1/4
  0.65 / 0.92 on fstress (the limit seen before: 1.0), 0.12-0.14 on barbarian. On the
  board, profile 15 built in 1259 ms, its dump identical to the PC's (pfcompare). The 8580
  list now has 10 chips and their average (for the 8580 work). When VICE's profiles change
  again, the same: copy, pfbuild, sweep the changed ones, check on the board.
- **End to end against residfp-grue (2026-12-18):** gloria, the board's own access log
  (60 s, the same writes for all three), R4AR 3488 grue, 30 s from the first sound; the
  picosid render (pipecheck --render) with the C64 output stage's 15.9 kHz lowpass, as
  residfp's ExternalFilter; the board via the U64 stream (its clock +13 ppm, corrected):

  | pair | 50 ms corr (median / 10th pct) | LSD dB | spectrum vs the reference |
  |------|------|------|------|
  | picosid model (PC) vs full residfp-grue | 0.997 / 0.983 | 0.90 | within 0.1 dB to 8 kHz, +0.4 above |
  | board vs full residfp-grue | 0.991 / 0.910 | 1.51 | flat to 4 kHz, -0.3 at 4-8k, -1.3 at 8-16k, -3.9 above |
  | board vs picosid model | 0.992 / 0.896 | 1.53 | |

  The model's own distance is small; the board's is its analog path (the PWM filter and
  output stage, the U64's audio input): the treble rolls off. No null through the analog
  path (phase). For scale: the fixed filter alone at 1/4 was 0.1-0.5, and summer spread
  off (clearly audible) 1.5-6, but that is a model error spread over the spectrum, not a
  treble roll-off.
  - Since socket 1 is unmapped the board sees reads too, and the access log prints them as
    `r` lines: their cycles belong to the next write's delta (gloria reads its own voice
    registers, 61K reads in 60 s). A dump of the write lines alone is 13x too short.
- ~~The access log's streaming stalls core 1 for >8 ms now and then~~ **Fixed
  (2026-12-18):** printf waited in stdio_usb for the 64-byte CDC buffer. Now printf
  goes through our own stdio driver into a 4 KB console ring, and core 1 sends from it
  each pass only what USB takes at once (`textPump`); a full ring drops whole lines and
  says "# console: N bytes dropped". The output log ('o') prints a line at a time while
  there is room; the profile dump ('d') still waits (`textBlocking`). CDC TX buffer 1024.
  Gloria 60 s with the access log streaming: 79013 writes, no overrun, no dropped lines,
  0 audio resyncs during play (the ~20-40 at a sidplay start come from the U64's reset,
  log or not). 'o' and 'd' arrive whole, no resyncs; self-test MATCH.

- **Jeff's "Commodore 64" stuttered on the 6581 (2026-12-18):** core 0 at 94-97% busy, the
  bus lag up to 1017/1024, ~6 audio resyncs a second. Two fixes, both identical to residfp
  (pvcheck: all 7 dumps on both chips, 3x fuzz):
  - Noise combined with another waveform, locked up (shift register and noise output 0, no
    test bit), takes the fast path: the tune's voice 3 sits in waveform $F. Jeff's tune 95.2%
    -> 98.0% of the voice parts on the fast path.
  - pv_clock3 compiled once per chip model (the model a constant): the 6581 path lost the
    8580's branches. Self-test 261 -> 252 CPU cycles per SID cycle, MATCH.
  - In play: core 0 ~89%, the audio fill steady at half, no resyncs.
- **Jeff's "6581 Doped Cows" (4x speed) still overloaded:** core 0 100%, bus lag ~1000,
  audible. Its self-test (pfexport of its first 8 s, rate 1/4): 285.7 CPU cycles per SID
  cycle, over the 280 budget; timed on the board, pv_clock3 itself 195 of them (gloria 168),
  writes and single cycles under 1; the rest (~85: output sums, frames, decoding) the same
  for both. A quarter of its envelope batches are frozen (sustain at fast rates; the others
  6-8%): envFrozen3 in registers, 285.7 -> 278.9.
  - **Then the clock: 300 MHz at 1.30 V** (was 276; the user's choice). The PIO delays keep
    their times in ns (sampler and write watcher ~320 ns into Φ2, reads ~110 ns, hold
    ~60 ns). Self-test 6581 250.9 / 8580 260.5 of 304, MATCH; profile builds from flash
    fine. Doped Cows in play: core 0 ~88%, bus lag <50, no resyncs; "sounds much better".
  - The 12-speed tune (7.6 writes per 1000 cycles) loads core 0 less than Doped Cows (4.9):
    the write rate isn't the cost.

- **Jeroen Tel's "DigiPiece for Telecomsoft": samples "awfully silent, like an 8580"
  (user, 2026-12-18).** It plays them through the filter: $D418 = $3x (LP+BP), $D417 = $F7
  (all voices filtered, resonance 15), voices triangle+pulse ($51); ~4600 $D418 writes/s.
  - The board keeps up (core 0 92-96%, no resyncs), profile 13 (6581).
  - The picosid model (pipecheck --render) is within ~2 dB of the full residfp-grue model
    (refrender) on it (AC RMS per second); a pure $D418 square: -2.5 dB.
  - The full model itself is quiet on it after the first second, on R3 4885, 2383 and
    R4AR 3488 alike. Laxity's Broken Ass (plain $D418 samples) plays loud on the board.
  - So: the filter's DC path in residfp-grue, not the port. To check: VICE's fork with the
    same profile, and the user's real R4AR (is it loud there?).
  - VICE 6581 engines (vsid, wav, 8 s, not warp: warp writes an empty wav),
    AC RMS of seconds 2-8 against gloria's as the scale: reSID ~0.73, stock reSIDfp ~0.33,
    residfp-grue R4AR 3488 ~0.38. So reSID plays these samples ~6 dB louder against the
    music; reSIDfp (stock and grue) is quiet, the picosid follows it. Which is right: the
    real chip decides (a recording of DigiPiece on the user's R4AR).

- **$D418 players that park the voices at $F9 (2026-12-20): Dooshek's Techno Mix 1/2,
  Jeroen Tel's Myth, Reiter's tunes, ZZR's Emphatic 4 intro.** Every waveform + test + gate,
  sustain F: the voices give a fixed DC that the volume scales, so the samples play on an
  8580 too (the user's 8580 plays them).
  - Load: core 0 was at 100% (65% of real time; the test bit with noise took the exact
    path). Fixed in d917bd5: 83-84% busy, no resyncs.
  - Level, 8580: picosid in 8580 mode (profile 28) against the user's 8580, both sockets
    0 dB: -9.4 dB, where normal tunes give -7.8 to -8.2 dB the same way (Coffee Bunker,
    La Mer, 8 Speed). So within ~1.3 dB of the chip.
  - Level, 6581: refrender, Techno Mix 1, AC RMS: "6581 average (22 chips)" 129 (profile 0;
    nearly silent on the board), the 6581 chip profiles 11-1405 (median ~410), the 8580
    average 2439, Wonderland XII 2899 for scale. The average sits at a null: from it,
    WaveOffset 1200 -> 712, 1800 -> 268; VoiceDC -200 -> 550, +200 -> 867; SummerShift
    200 -> 437 (`refrender --set "Resource=value;..."` over a profile). The parked voice's
    DC nearly cancels at the mixer with the averaged parameters. Whether real 6581s are
    loud here: a recording of Techno Mix 1 on a real 6581 decides; the profiles' fits
    don't pin this level down (11-1405 across chips).
  - **Jammer's Warped Speeds (8580) still overloads core 0 (2026-12-20):** 100% busy, bus
    lag 1023, ~500 audio resyncs in 25 s. Board bench (PV_TIMING, 2 s from 11 s, as a
    6581): 414 CPU cycles per SID cycle (budget 304): oscillators 148, envelopes 86, after
    pv_clock3 55, frames 20, single cycles 14, writes 4. All three voices' control
    registers are rewritten every ~250 cycles (noise combined with other waveforms, test,
    ring, sync; voice 1's gate). Exact oscillator batches (pvcheck probe, 30 s): noise shift
    pipeline 820k, noise+test with ring 649k (now fast: a noise output of 0 masks every
    output), noise without test with a shift every few cycles 433k, others 796k.
    - Tried and dropped: a fast-path branch for noise combined without test (waveNoise3,
      bit-exact, -13 on this tune but +3.4 on every other tune: the check sits at the top
      of waveFast3); an envelope loop with the state in locals (envActive3: worse, 86 -> 96,
      it skips no work). The patch is in the session scratchpad only.
    - What it would take: waveShift3 for more of the shift batches (probe shiftOk), and an
      envelope batch that schedules its events (the LFSR match, envPipeline, the counter
      step) instead of stepping each cycle. Judge speed with the board bench only.
    - **Measured again (2026-12-20), as the 8580 it is, normal build (no PV_TIMING): 351.3.**
      The timing build adds ~80 on Gloria and more here: judge changes on the normal build.
      The 6581 runs paid 60 for a whole-batch ring0 fallback the 8580 never takes. Split
      (timing build, 8580): oscillators 161 (Gloria's are 172: normal), envelopes 111
      (Gloria 39), single cycles 14, writes 4, sync fallback 3. Per batch: a fast envelope
      ~50, frozen ~100, exact ~190; voice 1's envelope was exact in 53% of batches.
    - The exact envelope batches (pvcheck built with PV_ENVSTAT, 30 s, 8580): 4.6 M of the
      9 M are the batch with the LFSR's rate match and nothing pending. The counter can't
      step in it, so it is now in closed form (`envMatch3`, ce6d6f0): **351.3 -> 331.6**,
      Gloria 223.1 -> 221.8. The other 4.4 M are the pipelines after the match (fast
      attack and release at exponential period 1, the counter stepping).
    - Tried and dropped (2026-12-20): `envExact3` with the state in locals (no gain:
      109.7 -> 118.5 as a loop, 112.7 unrolled); `envPipe3`, one pending pipeline in closed
      form (exact batches 9 M -> 146 k, envelopes 127 -> 109 in the timing build, but the
      normal build 331.6 -> 332.2 and Gloria 221.8 -> 224.9). Code layout alone moves
      Gloria by about 3. The patch is in the session scratchpad.
    - Live on the U64 with ce6d6f0: still 100% busy for about half of 25 s, bus lag
      ~1000/1024, 337 audio resyncs (about 500 before). About 10% short in the heavy
      passages. Left: single cycles through the fast paths (~5), an overload rule that
      steps the envelope counter on batch boundaries while behind (not bit-exact: the
      user's call), or a higher clock (also the user's call).
    - **Solved (2026-12-20, 36e0af0): plays live with no audio resyncs.** The user chose
      the overload rule ("ok if one tune out of 80k fails"). Measured on a bench of the
      tune's heaviest 2 s (16-18 s; the 11 s bench was not the worst), 8580, normal build:

      | Firmware | Exact | Rule forced on (`O`) |
      |---|---|---|
      | ce6d6f0 | 348.4 | - |
      | 09d5205, the rule | 348.4 | 324.5 |
      | 11fef19, noiseQuiet | 306.8 | 281.1 |
      | 36e0af0, envSleep, no drift | 303.8 | 277.8 |

      - `noiseQuiet` (bit-exact): the worst window's exact oscillator batches were combined
        noise locked up (wf $E/$F) at bit 19 or a pending shift. Locked, after one shift,
        with output 0, a shift moves zeros into zeros: waveRunFrom ignores bit 19.
      - `envSleep` (bit-exact, both modes): a frozen envelope (sustain level, or released to
        0) takes the fast path with no rate matches; envWake works its LFSR and exponential
        counter out from the cycles slept (matches every rate + 1 cycles). It helps every
        tune: idle load 65.5% -> 50.5% (6581), 66.8% -> 53.1% (8580); Gloria 220.5 / 239.1.
      - The rule (`pv_sid.approx`, on at 64 bus words behind, off below 16; the status
        line counts `overloads`): a rate match's batch is exact (envMatch3), its state kept
        in a shadow, and the step taken at once; pv_write (envelope registers), pv_clock and
        pv_reset put the shadow back. Pending pipelines are resolved at once (envApprox3).
        Frequency and pulse width writes skip the single cycles before them.
      - Wrong turns, measured with `pvcheck -b -a` (now the board's timing under the
        rule): resolving every step at once drifted by up to 36 (each gate toggle near a
        match moved the counter by 1-2, and it added up); moving every write to the batch
        boundary put gate and ADSR writes on the other side of an LFSR match, and the ADSR
        delay bug made notes late or missing: Coffee Bunker off by up to 255 even with the
        exact envelopes. Now the counter is off by 1 at most, in every dump.
      - Live (U64, 8580 mode): bus lag at most ~115, no audio resyncs in 25 s; the rule
        switches on ~90 times. (Each tune's start adds 65-80 audio resyncs to the counter,
        light tunes too: that is the U64's load and reset, not the tune.)
      - The threshold: at 64 the rule also switches on briefly in the two heaviest 6581
        tunes, Sledged (11 times in 25 s, lag up to 72-75, 98% busy) and Jungle (2 times);
        Justinblue tune 6, Tekno and Travelling Man stay exact. At 128 (tried) those stay
        exact, but Warped Speeds sits at lag 134-176, the audio fill touches 30 and it gets
        4 audio resyncs. The audio suffers from about lag 130, and Sledged needs 75: no
        threshold leaves both a margin, so 64 it is (the counter off by 1 at most).
      - Left: the RAM's .bss is 8 KB aligned and .data ends 72 bytes below a boundary: a
        little more code costs 8 KB of heap (106.7 KB instead of 114.9). Find what is
        aligned and place it so the padding goes. **Done (7272494):** the DMA rings.
    - **Every heavy tune exact (2026-12-20, after a review by Fable):** the write-heavy
      tunes were a different load from the benches. Sledged writes $D409 141,000 times a
      second; Jungle, Tekno and Justinblue ~94,000 (control and frequency writes); nearly
      every write has a single cycle or two before it, and those threw the fast paths'
      state away. A Sledged bench (0.4 s from 10 s: 2 s of it, 282,000 writes, made an
      image that didn't fit its slot and the board fell back to BOOTSEL).

      | Firmware (normal build) | Sledged | Warped Speeds 16-18 s | Gloria 6581 / 8580 |
      |---|---|---|---|
      | 75b4d23 | 301.3 | 303.8 | 220.5 / 239.1 |
      | 7272494, the DMA rings out of .bss | - | - | 220.4 |
      | e8e546a, runs survive single cycles | 246.4 | 294.5 | 220.2 / 238.9 |
      | 8f122c7, moving envelopes sleep | 246.8 | 266.1 | 223.9 / 239.6 |
      | d3c975a, waveRing0, shiftPipe3 | 246.9 | 271.4 | 225.4 / 241.8 |

      - 7272494: the audio ring's 8 KB alignment made .bss start at the next 8 KB boundary.
        Both DMA rings now sit at the top of RAM, the heap's limit (HEAP_LIMIT) below them:
        code costs heap byte for byte.
      - e8e546a: pv_clock counts the runs down instead of zeroing them and leaves sleeping
        envelopes asleep; a pulse width write keeps the runs, a control write keeps the
        envelope's unless the gate changes; voiceSync returns at once with no sync bit.
      - 8f122c7 (envStep): an envelope in attack, decay or release steps at a fixed period
        with nothing pending, and after each step its state is the same; it sleeps with its
        counter stepping, and envWake works the pipelines out from the last step. Runs stop
        before a threshold, 0xff, 0 or the sustain level. Gloria pays ~2.7 on the 6581
        (221.2 with PV_STEP=0).
      - Live on the U64 (busy avg / max %, bus lag max; no audio resyncs in any):
        Sledged 91.9 / 93.1, 6; Jungle 76.5, 4; Justinblue tune 6 79.3, 5; Tekno 79.0, 4;
        **Warped Speeds 82.3 / 88.7, 22: the overload rule never switches on.** It stays as
        a safety net (and is exact in the stepping runs: pvcheck -a, Warped Speeds' counter
        off in 0.08% of voice cycles, was 5.57%).
      - d3c975a: ranks 15-30 of the scan, played on the board, found YeyuyS stalling
        (bus lag 997): voice 1 ringed by voice 3, voice 3 on a combined sawtooth (the
        6581's MSB pulldown). Every such batch went through pv_clock 3 times (timing
        build: 45.5 per SID cycle). Now waveRing0 runs voice 3 first. YeyuyS bench
        (2 s from 12 s) 270.9 -> 247.8; live 75%, lag 47.
        Also from fuzzing: noiseQuiet (11fef19) had left the shift pipeline at 0 on the
        fast path, and a waveform change before its phase 2 then wrote the wrong
        output back (seed 191, at cycle 99,980,785). The fast path now keeps the
        pipeline. Warped Speeds' bench went from 266.1 to 271.4. Live it's unchanged: 82.1 /
        88.6, lag 14, and Sledged 91.4, lag 6. pvcheck's even fuzz seeds were the next odd seed's
        ("| 1"); they're mixed now.
      - **HVSC scan 2 (2026-12-20/21, `hvsc-scan2.md`):** all of HVSC on both models,
        exact everywhere, with a cost model calibrated on the board. 93 songs fell behind;
        nearly all were voices held on combined noise, each now on a fast path (exact on
        every saved dump, both models, the LAZY_RUN=37 build, fuzz) and played live:
        a963603 noiseStill (frequency 0: Ryshka 344.7 -> 241.4, live 78-82%),
        d9c652a noiseDark (output masked off, the register refilled by a test bit: First
        Digi 206.0, live 69%), 6ec6ac7 (test and ring with a test-held ring source:
        Hermanni 219.9, live 73-78% on both chips), dc27aec (noise+pulse, test, ring: the
        table is 0xfff, ring moves nothing; Kanke Lakritsnapp 93%, Indicator part 1 77%,
        Glitch Bitch 76% live, all 6581). Benches at 6ec6ac7: Sledged 247.7, Warped Speeds
        271.2, Gloria 225.0 / 241.2; dc27aec's Gloria 225.0. Left: Lft's Scene Spirit
        on the 8580 (three envelopes at rate 0: overload rule 26 times in 184 s, lag 83).
        Recorded against the real 8580: the same but for 7 audio resyncs in 180 s (~2 ms
        holds), each at a lag of 86-109: the rule came on at 64, the 2 ms audio ring runs
        dry at ~85. The rule now switches on at 32 and off at 8: no resyncs, lag 62 at most,
        the rule ~70 times in 180 s (envelopes off by one step at most, in 0.01% of voice
        cycles); the lean build one resync in 200 s (lag 87). Released as 0.5.
      - Left from the review, not done: a 1-2 cycle pv_clockN for the single cycles
        (Sledged: ~25 of 336 in the timing build), one shared run for the three envelopes,
        a precomputed kind byte for waveFast3's dispatch, filter writes without single
        cycles, and core0Loop's per-word checks. pvcheck's fuzz has no model or pulldown
        switches.
  - **RAM:** the firmware runs from RAM (.text ~115 KB); the heap region is from __end__ to
    0x20080000 (~107 KB), and ~82 KB of it is claimed at boot ("74876 in use, 7384 free in
    the arena" is malloc's view, not the headroom). Inlining a big function into every
    voice and model (+79 KB of .text) left no heap: the board hung at boot without USB, and
    with the A/B slots there is no BOOTSEL fallback (the user had to hold BOOT).
  - The sample loudness setting (config protocol) is applied only on the 8580
    (`pfilter8580.c` volumeDC); on the 6581 it is stored and does nothing.

## The Ultimate 64 menu (2026-12-19, on the user's U64E-II)

U64 firmware work in a local worktree of 1541ultimate, branch
`feat/picosid`, not pushed upstream:

- Detection: the "PICOSID" identify before the PD-SID detect; the socket shows as "picosid".
- Settings page "SID Socket N: picosid": Profile (read from the board), Save as Board
  Default, Autoconfig 6581 / 8580 Profile (U64 flash): the SID player switches the board to
  the profile for the tune's chip.
- Menu mute: the user's socket audio is jumpered as dry out (straight from the socket, past
  the U64's mixer), so a held note went on in the menu. picosid command $09 (34e3e7f) fades
  the output; the U64 sends it on freeze/unfreeze. **Works** (the user, 2026-12-19).
- Profile switch mutes the output during the build (0480411): heard as better.

Not done: U2+ support.

**Autoconfig tried on the U64 (2026-12-19): the board never switched.** SID Player
Autoconfig enabled, tunes played over REST (`runners:sidplay`), judged from the U64's
audio stream (a profile build shows as ~0.8 s of silence; Doped Cows plays at ~5000 RMS
on a 6581 profile, ~2000 on the 8580 average). A manual switch over REST (the Profile
item) works; after an 8580 and a 6581 tune the board stayed on its profile and the
Profile item didn't change. Cause, from the code: the autoconfig runs during the player's
load with the C64 stopped and its I/O possibly banked out, and the picosid device didn't
force `MODE_ULTIMAX` as ARMSID, SwinSID and FPGASID do in their `SetSidType`, so the
profile query read RAM (-1: "no answer", board left alone). Fix: `1318d200` on
`feat/picosid`, I/O forced on for every picosid
access. Not yet installed or tested.
- Autoconfig's mixer: `SetMixerAutoSid` gives a socket whose volume is OFF 0x80, centered,
  so after a SID tune a dry-out socket plays through the mixer too.

## Core 0's load: La Mer fixed (2026-12-19, on the board)

La Mer by LMan (8580; voice 3 plays samples with the test bit, ~32000 writes/s) took core 0
to 100% (avg 96.1%), with bus lag up to 1000/1024 and audio resyncs during play. Chaos 2000
and Age We Aceeed were fine (84-92%). The fixes, bench = the self-test's core 0 figure in
CPU cycles per SID cycle (budget 304), on Gloria (the default dump) and on a La Mer excerpt
(`PICOSID_BENCH_DUMP`):

| Change | Gloria | La Mer |
|---|---|---|
| before | 269.7* | 304.0 |
| waveShift3: noise shifts on a fast path (a71719d) | 269.7 | 297.3 |
| frames published in groups of 4, tail cached (2bb22fd) | 266.4 | 294.0 |
| frame sums in registers (d0ea798) | 259.6 | 286.7 |
| the ring's frame inline (d0ea798) | 244.5 | 273.1 |

(*with waveShift3; 6581 Gloria: 248.2 -> 226.1.) Live on the C128 (U2+ player, 8580
profile): La Mer avg 85.9%, max 89.8%, bus lag max 58, no audio resyncs; Chaos 2000
75-81%; Age We Aceeed 79-82%.

- What `PV_TIMING` showed (Gloria): the oscillators' fast paths ~144 CPU cycles per SID
  cycle, the envelopes ~31, the sums and frames after each batch ~70 (now much less).
  DWT reads cost: the timing build runs ~20 slower overall.
- Tried and measured at ~0: a general per-cycle envelope path, keeping a voice's
  untouched fast-path run across writes and single cycles.
- Left (La Mer-specific, measured upper bounds): frozen envelopes ~13 (voice 3 sits at
  sustain $FF, rate 0: an LFSR match every 9 cycles), single cycles before writes ~7.

## The 6581 group averages (2026-12-19, on both boards)

residfp-grue's three new 6581 profiles (1cd2379: the dark, medium and light groups of the
22-chip average) are profiles **36-38**, appended after the 8580s (residfp-grue lists them
after the 22-chip average; our copy appends them so no number moves).
- Rate sweep at 1/4 (fstress, barbarian): level 0.0 dB, LSD 0.5-0.7 / 0.1-0.2, as the
  others. pfbuild = pfexport (identical); the board's builds (~1.16 s) = the PC's, all three
  (dumped on the U64's board). Classes (profileclass.py): dark 224 Hz, mid 465, light 1600.
- **Bug found by them:** the firmware took every profile from `pf_profile6581_count()` up
  for an 8580 (right only while there were 25 6581s): 36 played as "model 8580" and the
  8580 average counted as a 6581 default. sidconfig now has the 8580 range
  (`first8580`..`end8580`); configcheck has the appended case.
- The `d` dump restarted the board halfway (the console's blocking wait didn't feed the
  watchdog): fed now while core 0 lives. The USB console also loses bytes in a 200 KB dump,
  so `pfdump.py` merges several dumps (three were enough).
- picoconf: names shortened to "6581 ... avg (N chips)" (27 characters fit).
- U64 menu (`3c54f0c6` on `feat/picosid`): the names; Autoconf 6581 now lists the 6581s
  alone (0-24, 36-38) by index, so stored values keep their profiles. Built with the
  autoconfig fix (update.ue2, 2026-12-19 23:43), not yet installed.
- Wonderland XII Digi part 1 (Swallow) on the U64's board, 8580 average: core 0 98.4% avg
  on the board's older firmware, 86.1% on today's (bus lag max 21 -> 5, no audio resyncs).

## Recorded against residfp and a real 8580 (2026-12-20, v0.4 on the U64's board)

The U64's audio stream, compared with refrender renders of vsid dumps of the same tunes
(aligned by the envelopes, one gain; LSD in third-octave bands, 60 Hz-12 kHz):

- **Wonderland XII Digi part 1** (6581 tune, ~44000 writes/s), profile 0 vs residfp's 6581
  average: level within +-0.7 dB every second, no dropouts in 65 s. The spectrum is flat
  to 4 kHz, then the board's known rolloff (-3 dB at 8-16 kHz, -6 at 20 kHz); the
  render's energy below 30 Hz (the digi's $D418 steps) the U64's input doesn't pass.
- **8 Speed Thingy (VE-8x)**, picosid (8580 average, socket 1, panned left) and the real
  8580 (socket 2, right) in one take: against residfp's 8580 average LSD 0.6 dB
  (picosid) and 0.4 (the chip). picosid against the chip: within 0.2 dB to 8 kHz, -0.8
  at 8-16k, -2.2 above; waveform correlation 0.946, envelope 0.995. Load 82.4% avg, 86.7%
  max, nothing dropped; the 16 audio resyncs all at the tune's start (the player's reset).
- **La Mer** (LMan, 8580 tune, ~32000 writes/s), the same setup: LSD 0.7 dB against
  residfp for both. picosid against the chip: within 0.3 dB to 8 kHz, -1.9 above;
  waveform correlation 0.961 (per second median 0.974), envelope 0.985, no dropouts. Load
  87.4% avg, 92.5% max. The first ~3 s correlate less: the audio buffer refills after the
  start's resyncs (fill 1035 -> 2048), so the delay grows to 8.3 ms (~0.08% slow meanwhile).
- **Coffee Bunker** (LMan, 8580 tune), the same setup: the heaviest so far, core 0 89.7%
  avg, 95.1% max, nothing dropped, resyncs only at the start. LSD 0.7 (picosid) and 0.8
  (the chip) against residfp; picosid against the chip: within 0.4 dB to 8 kHz, -1.7
  above, waveform correlation 0.940, envelope 0.995 (seconds 6-23 lower, 0.83-0.9: the
  spectra differ ~1 dB there, this chip's filter against the average). Notes after a
  silence start ~5 ms earlier on the chip than on picosid, and picosid's onsets match
  residfp's within 0.2 ms: a chip-vs-model difference (the envelope's counter state?), not
  the board.
- **picosid was 8.36 ms behind the chip:** the audio buffer (`audio fill` 2048 frames at
  246314 frames/s = 8.3 ms). A stereo tune with picosid in one socket and a real SID in
  the other played one side 8 ms late. **Now 2.13 ms** (2026-12-20): the status line has
  the lowest fill of each second (`audio fill N (min M)`); during play the dips were 15-30
  frames, at most 130 (Coffee Bunker, La Mer, Wonderland, 8 Speed; console read), so
  the target is 512 frames (`PICOSID_AUDIO_TARGET`), with no resyncs during play. A C64
  reset drains the ring whatever its size: ~67 resyncs at a tune's start (16-19 before),
  in the silence. Flash writes pause the audio DMA on purpose, so saves don't drain it.
- U64 notes: with the SID player's autoconfig on, the player sets the mixer itself (the
  chosen socket centred), so manual mixer settings need autoconfig off. Both sockets at
  $D400 both play; once socket 2 stayed silent until the addresses were set again.

## D. Later: the FPGA

1. Talk to Gideon (licensing, interest).
2. Build a stock U2+ to get the real resource numbers.
3. VHDL from the reduced C model, with a GHDL testbench (bit-exact against C).
4. A U2+ "SID lab" build (second drive and others dropped).

**Parked 2026-12-21: the filter's tables don't fit the U2+.** The study below (the same day)
found ~16 free M9K against 19 for the coarsest table set (512-step, at the edge of audible)
and 30-53 for one that sounds like the board; the user called it a dead end. Logic and
multipliers would fit: what could revive it is a model without the large tables (the curves
computed, e.g. fitted per piece), which would be a new model to verify first. The plan was:
the filter first, inside UltiSID (its voices kept), later a whole SID of our own (so GPL is
fine), the second drive dropped for room. The empty branch `feat/u2p-filter` was deleted.

- **The stock U2+ (Cyclone IV EP4CE22, the Dec 7 master fit):** 21,946 / 22,320 LEs (98%),
  56 / 66 M9K, 16 / 132 9-bit multipliers, 62.5 MHz. UltiSID (stereo, 8 voices): 2,093 LEs,
  13 M9K, 10 multipliers; each of its two filters ~255 LEs and 2 M9K. The second drive:
  ~3,390 LEs, 2 M9K.
- **Logic fits**, **block RAM doesn't.** About 16 M9K would be free (10 + UltiSID's two
  filter RAMs 4 + the drive 2). The swap is `mult_acc` + `sid_filter` + `sid_mixer`: the
  model needs every voice separately (the spreads' sum of squares, the voice DC by envelope).
- **Coarser tables, measured** (`firmware/host/fpgatables.sh`, screen in
  `out/fpgatab/screen.txt`; 4 profiles x 7 tunes; LSD vs the full model, the yardstick
  "summer spread off" is 1.0-6 dB): -DPF_SHIFT=n builds the fixed filter with every 2^n-th
  entry, -DPF_AVGIDX=1 indexes the summer and mixer tables by the average (sum / n: one
  table of PF_N entries per input count, a multiply by 1/n in the FPGA).
  - 128-step (n 7): the same as the board's 64-step (LSD <= 0.4).
  - 256-step: <= 0.5, but 1.0 on R4AR 3488 with filter_4mat (heavy drive).
  - 512-step: up to 0.9, and 1.8 on that one.
  - **Average indexing costs nothing** (within 0.1 dB of the sum-indexed variant at every
    step), so the remaining error is in the other tables (resonance, volume, op-amp, VCR).
  - M9K for one table set (shared by both SIDs if they use one profile;
    `firmware/host/fpgam9k.py`): 172 as on the board, 53 at 128-step + average, 30 at 256-step + average, 19
    at 512-step + average. The resonance and volume tables (16 each) are then most of it.
  - Not yet tried: the small tables (op-amp, VCR) at full resolution and only the large
    ones coarse; only the current resonance and volume tables in block RAM, reloaded on a
    write; dropping more of the U2+ (tape, sampler, ACIA: 8 M9K).
- The board firmware is unchanged by these options (the lean build is byte-identical).

## Open (2026-12-18, at the board)

- **The chip switch works on the board (2026-12-18).** The cause: residfp's own `SID`
  in the profile build (`setChipModel`) built a 40 KB pulldown table into residfp's cache;
  a same-chip switch got it back from the cache, a chip change needed a second 40 KB that
  wasn't there (the write faulted). Now:
  - the board keeps one pulldown table, refilled in place on a chip or strength change
    (`WaveformCalculator::fillPulldownTable`), taken from the heap once after the
    power-on build (and the build's cached copy dropped first);
  - a RESIDFP_SAMPLED build doesn't build pulldowns at all (`SID.cpp`: it never clocks
    the voices). The 6581 build got faster too: 1261 ms (was 1445).
  - Board: 5 switches 6581 <-> 8580 in a row, heap stable (48 KB free); **8580 self-test
    MATCH, 261.9 CPU cycles per SID cycle**; 6581 MATCH, 260.7.
  - Console key **c**: a chip switch without the C64 (reference 6581 <-> profile 25), a
    test only (the C64's settings don't follow).
  - On the way: commits d3f9c42 and 0fea9f3 did NOT boot (a static 40 KB table, then a
    second malloc beside the cached one: out of heap at power-on, to BOOTSEL). A boot
    crash's fault record now survives BOOTSEL (scratch 0 cleared after the BOOTSEL
    decision; only scratch 0 and 1, the PC, survive the bootrom's reboot), so flashing
    3ed44c5-or-later and pressing i shows it.
- **6581 self-test on the board: MATCH, 260.8 CPU cycles per SID cycle** (budget 280;
  ~248 before the 8580 branches in the fast path).
- **Paddles: done (2026-12-19).** picosid measures POT X/Y as a SID does (PIO on GPIO 28/29:
  ~256 Phi2 cycles low, then the count until the pin reads high), with the POT modes
  (as a SID, Commodore, Atari, calibrated), a range trim, and the calibration in
  picoconf. Tested in a C128 with Commodore paddles. On the Ultimate 64 Elite-II the
  paddles don't reach the SID sockets (GideonZ/1541ultimate#1215).

## The bus sampler reads later: C128 at 2 MHz (2026-12-30)

- **The fault (the user's PAL C128, v0.5.1):** Crest's "Risen from Oblivion" (VIC-II version),
  the tune after the family picture, sounded harsh on the 8580 and broken on a 6581. The
  counters were clean. The access log ('w') against x128sc's SID dump of the same tune: 3577
  of 5690 filter writes ($D416-$D418) wrong, each one the right value with bits of $D4 added
  ($F1 -> $F5, $1F -> $DF); all the other registers right.
- **The cause:** the player runs at 2 MHz, and the 8502 puts the data on the bus later than a
  6510. At ~333 ns after the edge the byte before was still there: $D4, the high byte of
  STA $D4xx.
- **The sweep (reading points 333-436 ns, 4 s each):** wrong $D417/$D418 values at 333 ns,
  none at 346 and later. Now ~410 ns, the sampler and the write watchers (BUSPIO_LATE,
  WRITEPIO_LATE). piosim.py's bus now has the data valid only from 110 PIO cycles: the old
  timing fails there, the new one passes.
- **The user, with the sweep build at ~413 ns:** "sounds much better now" (profile 16).
- **The clean build on the C128's board (lean):** 12 s of the demo's log without a
  wrong $D417/$D418 value; the user: "sounds stable now".
- **On the U64E-II (PAL, socket 1, profile and settings kept), before and after the update:** every
  value to $D400-$D418 and read back, 153,600 writes each: 0 wrong both times. Cybernoid,
  recorded: 0.9993 median correlation, octave bands within 0.03 dB (two runs of one firmware:
  0.95-0.99, the start differs). picoflash twice, the second time received with the new
  timing: 31 of 31 frames, none sent again.
- **Not tested yet:** a real C64, and NTSC (a shorter high phase, ~489 ns).
- The console's keys '1'-'3' mute the voices: don't reuse the digits in a test build.

## $D418 sample levels: Mahoney's 8-bit samples (2027-01-01, branch sid-levels)

- **The fault:** Mahoney's "Musik Run/Stop" (all of $D418 as an 8-bit DAC, two voices routed
  into the filter) was distorted: the model's 256 levels were wrong against two real 6581s
  (1185 and 6581R4AR 3488), recorded on a U64E-II.
- **Two causes:** the 6581's volume steps aren't even (the step from 7 to 8 is the largest), and
  a voice routed into the filter moves the mixer's DC (as the 8580's switch DC). Both are after
  the filter, so its state doesn't change.
- **The filter (pfilter6581):** `routeDC` in the old padding word, the sum per register write
  (`mixRouteDC`), one addition a step; with the limits now always applied after the spread.
- **On the PC (the board's code, 1/4 rate), levels against real chip 6, before -> after:** 1185
  12.0 -> 4.3 %, 3488 18.1 -> 2.6 %, 4486 21.4 -> 16.4 %, 22-chip average 25.4 -> 4.3 %.
- **On the C128's board, from floppy** (update 31 of 31 frames, none again, confirmed; the
  analogue output recorded): the levels follow the new model within 3 % after one smooth
  curve, the old model 12-16 %. That curve is a compression in the analogue path (the C128's or
  the board's output circuit, or the mixer's line input), not the firmware's limiter: these
  samples stay below its knee (raw 15200-36400). Against the real chip the recordings went from
  18.6 to 15.1 % (1185) and 27.5 to 14.8 % (average).
- **Not done:** the self-test on the board (needs USB): the cost is one addition and the limits
  per filter step. The user approved the sound (recordings) on 2027-01-01; released as 0.5.3.
- The update is four parts now (495 blocks): a hand-made disk needs all `picosid.upd[1-9]`.
- `PICOSID_RAW_OUT=file` with `refrender --fixed-filter --fixed-div 4 --fixed-avg` writes the
  filter's raw output, as the board's output stage gets it.
