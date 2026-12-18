residfp-grue
============

**libresidfp with a 6581 filter model fitted to real chips.** It is the reSIDfp of the
VICE fork [vice-gsync](https://github.com/grue74/vice-gsync), split out with its history
so that other programs can use it.

- Base: upstream [libresidfp](https://github.com/libsidplayfp/libresidfp) git head
  (1.3.0a), plus about 1,800 lines of changes. Upstream's own README is
  [README.libresidfp.md](README.libresidfp.md).
- Used by vice-gsync ("reSIDfp-grue" in its SID settings) and by
  [flipSID](https://gitlab.com/dahliazone/c64/flipsid) (its fourth engine).
- The full story, with the measurements, scores and listening samples, is on the
  **[SID chip test site](https://voidhole.com/~grue/sidtest/)**. This page is the short
  version.
- The 6581 work is in use; **the 8580 work is in progress**.

Changes are made in vice-gsync first (`vice/src/lib/libresidfp`) and brought over here.
Each commit message names the fork commit it came from.


Why
---

Stock reSIDfp is a good model of the 6581 circuit, but its numbers come from one chip.
Every 6581 is made from the same masks, so the circuit is the same on every chip; what
differs is the **process** (above all the transistors' threshold voltage), which makes a
chip darker or brighter. The settings reSIDfp had couldn't express that, and some parts
of the model did things no real chip does.

So real chips were recorded playing a test program on an Ultimate 64, the emulator played
the same program, and the two were compared step by step in third-octave bands. The
score is the average level difference in dB (0 = identical; the same chip recorded twice
scores about 0.1 dB on the test). Some results
([model page](https://voidhole.com/~grue/sidtest/model.html)):

| | Stock reSIDfp | Fitted |
|---|---|---|
| Chip 13 (6581R4AR 3488), the whole filter test | 5.50 dB | 2.30 dB |
| Nine whole songs on other people's 6581R4s (not used in any fit) | 5.77 dB | 4.23 dB with chip 13's model, 3.30 dB with one darkness value per chip |
| Trurl's 6581 0784, the filter test | 8.96 dB | 1.91 dB |

Every result is also checked by ear: the listening decides, the numbers point the way.


What changed
------------

### 6581

| Stock reSIDfp | Change | Setter |
|---|---|---|
| The cutoff DAC has a fixed span (2.63 V over FC 0-2047); real chips are steeper | DAC slope | `setFilter6581DacSlope` |
| The threshold voltage Vth is a constant (1.31 V), but it's the main difference between chips | Vth offset | `setFilter6581VthOffset` |
| The cutoff curve has one fixed shape | 9-knot shape correction, in mV | `setFilter6581CurveShape` |
| The waveform DAC saturates through a cubic: a buzz under quiet filtered sounds that chips don't have | Switchable | `setWaveDacSaturation` |
| The voice swing is a fixed guess (a FIXME in the code) | Voice range, voice DC | `setFilter6581VoiceRange`, `setFilter6581VoiceDC` |
| The filter summer treats its inputs as one averaged input: distortion missing when several voices play | Summer spread, summer shift | `setFilter6581SummerSpread`, `setFilter6581SummerShift` |
| The output mixer the same: mixed filter modes (LP+BP, notch) too loud | Mixer spread | `setFilter6581MixerSpread` |
| The resonance doesn't grow enough with the level | Resonance Q, resonance strength, op-amp gain and load | `setFilter6581ResonanceQ`, `setFilterResonanceStrength`, `setFilter6581OpampGain`, `setFilter6581OpampLoad` |
| C1 and C2 are equal; on a real chip they aren't | Capacitor mismatch | `setFilterCapacitors` |
| The snake current was rounded to an integer: the cutoff moved in ~5 % steps | Fixed; a scale | `setFilter6581SnakeScale` |
| The DAC ratio and the wave offset are fixed | Settable | `setFilter6581DacRatio`, `setOffset6581Value` |
| No leak past 3OFF, the filter and the volume; real 6581s leak there at -46 to -57 dB | Oscillator leak, envelope-0 leak (off by default) | `setLeak6581`, `setEnvLeak6581` |
| The volume amplifier and output transistor aren't modelled | Output stage (experimental) | `setFilter6581OutputStage` |

The [circuit page](https://voidhole.com/~grue/sidtest/circuit.html) shows where these
parts sit on the die, and the [leak page](https://voidhole.com/~grue/sidtest/leak.html)
has the leak measurements.

The board's filter capacitors: upstream's `set6581caps(CAPS2200)` (the 2200 pF that
Commodore fitted in the **SX-64**; a C64 has 470 pF) works together with all of the
above. Measured on a 6581 recorded in an SX-64 with its original capacitors: the
lowpass floor sits where 470 pF fits rendered with `CAPS2200` put it, and vice-gsync's
profile "6581 4383 Trurl SX-64" (v3.10-gsync-28) is that chip fitted with `CAPS2200`
held. In the fork's tools the capacitors are part of a chip profile.

### 8580 (work in progress)

- **Cutoff DAC bit weights from real chips.** reSIDfp took the 11 cutoff bits as exact
  doubles; on three measured 8580R5s the low bits are about 11 % weaker, easing to about
  4 % for the top bits. The cutoff matches those chips within about 1 % (FC 4-2047), and
  deep bass (kick drums like Fortress of Narzod's) is no longer 1.5-3 dB too weak.
- **Resonance 5 % weaker** (measured chips, chosen by ear). `setFilterResonanceStrength`
  1.0 now means the measured chips.
- **Measured envelope DAC, pulse+triangle level, output noise, filter paths** (Golem
  against chips 15 and 23, chosen by ear): the 256-step envelope DAC measured on the
  chips; the pulse+triangle waveform at the chips' level against pulse width; the added
  output noise 12 dB lower (`setNoiseLevel` 3, the chips' own noise floor); softer
  filter-routing thumps; a little of the unrouted voices into the filter input and of
  the routed voices past the filter. Golem's tune score 4.57 -> 2.53.
- **Per-chip 8580 settings** (fitted to five recorded 8580R5s): `setFilter8580Resonance`
  (resonance strength, 1.0 = the model), `setFilter8580SwitchDC` (the DC step when a
  voice is routed into the filter; default the measured -205, 0 = upstream's click) and
  `setFilter8580SampleLevel` (a DC term proportional to the volume register: samples
  played through $D418 at a chip's level; 0 = as before, about -13 dB re a full voice,
  +40 = the measured chips 15 and 23, -26 dB). The resonance is shared by all 8580s in
  a process (one 8580 filter config); the other two are per SID. Defaults give
  bit-identical output.
- Not modelled yet: the real chips' resonance fading as the cutoff rises. More changes
  are being tried; expect the 8580 to change.

### Library

- **Per-chip filter configuration.** `SID(true)` gives a 6581 its own filter tables, so
  chips with different settings can play in one process at once (multi-SID with a
  profile per SID). `SID()` / `SID(false)` shares the process-wide tables as upstream
  does. A 6581 with its own tables builds them when it is set up (tens of ms, on 6
  threads).
- `estimate6581Cutoffs()` gives the cutoff in Hz for given FC values, for curve graphs.
- `setNoiseLevel()`: the level of reSIDfp's dither noise.
- Faster filter code with a fitted profile (14 %, then 9-13 % more), with bit-identical
  output.
- No `std::call_once` (a function-local static instead).


Chip profiles
-------------

The settings above are fitted per chip, and the library has the profiles: 25 for the
6581 and 6 for the 8580 (`src/chip_profiles_6581.inc`, `src/chip_profiles_8580.inc`;
vice-gsync's SID settings show the same list). Apply one with `src/ChipProfiles.h`:

```cpp
reSIDfp::SID sid(true);   // its own 6581 filter tables
sid.setChipModel(reSIDfp::MOS6581);
reSIDfp::applyChipProfile(sid, "6581R4AR 3488 grue");   // false if no such profile
```

It makes the calls vice-gsync makes for a chip with its own profile, in the same order,
so the sound is VICE's. Settings a profile doesn't name are stock reSIDfp's, so switching
profiles leaves nothing of the previous one. `chipProfileCount()` / `chipProfile()` list
them, and `parseChipSettings6581()` reads a `Resource=value;...` string the way VICE
does (a profile file exported from vice-gsync is XML: join its `<setting resource=...
value=...>` pairs into such a string).

- A 6581 made with `SID()` shares the filter tables with every other such 6581, so a
  profile applied to one applies to them all. Use `SID(true)` for chips with different
  profiles.
- The 8580's cutoff curve and resonance are shared by every 8580 in the process: the last
  profile applied sets them for all. Its filter-switch DC and sample level are the chip's.

6581:

- **6581 average (16 chips)**: the 16 recorded chips' average cutoff curve, with every
  other setting the median of their profiles. A better general choice than stock when the
  chip a tune was made on isn't known: stock reSIDfp is brighter than 12-13 of the 16.
- 6581: 1283, 2383, 3284, 3384, 3484, 1185, 2185 (Grue), 0784, 3384, 3084 (Trurl), 0586 (Rixa)
- 6581R3: 4885 (Rixa), 4885, 0686 (Grue), 4885 (Trurl; the brightest chip measured), 4785,
  0486S (Trurl)
- 6581R4AR: 3488 (Grue), 5286, 4486, 3789 (Trurl)
- 6581 4383 (Trurl) twice, as the chip sounds very different on the two boards:
  **6581 4383 Trurl SX-64** in an SX-64 with its 2200 pF capacitors (`CAPS2200`), and
  **6581 4383 Trurl** in a C64 with the normal 470 pF.
- 6581R4AR 3488 dead (Grue): Grue's chip of 2008, from Antti Lankila's analysis of its
  recording. The chip has since died.

8580 (the 8580 settings above; work in progress):

- **8580 average (5 chips)** (the default), and **8580 model, reSIDfp sample level**: the
  model fitted to Grue's chips 15 and 23 (the default up to v3.10-gsync-26) with stock
  reSIDfp's louder volume-register samples.
- 8580R5: 5092, 3488 (Grue), 0689 (Rixa), 1489 (Trurl)

Compare them on the [chips page](https://voidhole.com/~grue/sidtest/chips.html) and
listen to them on the [player page](https://voidhole.com/~grue/sidtest/vsid.html).


Help by recording your chip
---------------------------

More chips make the model and the average better. Run the
[SID chip test program](https://voidhole.com/~grue/sidtest/) on your C64
([how to record](https://voidhole.com/~grue/sidtest/record.html)) and
[upload the recording](https://voidhole.com/~grue/sidtest/upload.html).


Building and using it
---------------------

It builds like upstream libresidfp: `autoreconf -vfi`, `./configure`, `make` (options in
[README.libresidfp.md](README.libresidfp.md)).

The class names, headers and namespace (`reSIDfp`) are upstream's. To link it beside
upstream libresidfp (as flipSID does, through libsidplayfp), compile it with
`-DreSIDfp=reSIDfpGrue` and leave out `src/version.cc` and `src/residfp/residfp.cpp`,
which define the same `extern "C"` symbols as upstream.


Credits and license
-------------------

- Dag Lem (reSID), Antti Lankila (reSID-fp) and Leandro Nini (reSIDfp, libresidfp): see
  [README.libresidfp.md](README.libresidfp.md).
- Grue: the changes above. Chips recorded by Grue, Trurl and Rixa.

GPL-2.0-or-later, as upstream: see [COPYING](COPYING).
