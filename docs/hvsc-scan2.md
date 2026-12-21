# HVSC scan 2 (2026-12-20/21, overnight)

The second scan of all of HVSC (86,478 songs, BASIC tunes left out), with
`firmware/tools/hvscscan2.py`. What's new against the first (`hvsc-load.md`):

- **Both chip models** for every song (pvcheck as the 6581 and as the 8580), each against
  residfp-grue every cycle.
- **A cost model calibrated on the board** (d3c975a's benches: YeyuyS 247.8, and 270.9
  without waveRing0; Sledged 246.9; Warped Speeds 271.4), from pvcheck's per-window counts.
  The first scan's estimate missed YeyuyS: it counted a batch run cycle by cycle as a
  fast one. Now, from the same counts, the old YeyuyS gets windows up to 464 and falls
  82 ms behind, and the fixed one 247 at most.
- **Falling behind** (`behind81/85`, ms): a queue of the windows over budget (304). A
  stall shows here even when the average is light.
- **SID reads**: a VICE build that logs reads in its dump file (a local branch of a VICE
  fork, `picosid-scan`, not published). Pots, OSC3, ENV3, write-only registers, other
  chips.
- **The chip of each write**: upstream VICE's dump gives every chip's writes as
  $00-$1F, so the first scan mixed the second and third SID's writes into the first
  SID's (~440 multi-SID tunes: their figures are wrong there, and `other` was always 0).
- **Per-register write rates** (`w_00`..`w_18`), **digi tags** (`$D418` samples, pulse
  width (PWM) samples, test-bit samples, frequency samples) and **filter use** (the modes
  with a voice routed and seconds in each; band-pass seconds; the largest resonance).

vsid: the headless build, `-default` (none of the user's VICE settings), the reSID
engine at its fast sampling and 11,025 Hz (the samples go nowhere: the dump device keeps
only the register accesses, but the engine still runs, for OSC3/ENV3 reads), 30 s per
song. vsid runs on x64's CPU core, not x64sc's. 44 jobs on the PC: pass 1 took 4 h 15 min
(22:00-02:14), ~340 songs a minute.

## Pass 2

The 300 heaviest songs by either model's worst second, and every song that went over
budget, fell behind, ran more than 1% of its cycles in whole-batch fallbacks or differed
from residfp-grue (`scan2pick.py`: 541 songs), again for 180 s: later parts of a tune (Warped
Speeds' heaviest part is at 16-18 s, Kanke Lakritsnapp's at 156-176 s). Pass 2 ran on the
night's fixed firmware (6ec6ac7), pass 2b on dc27aec.

## Results

Files: `hvsc-scan2/pass1.csv.gz` (every song, 30 s), `hvsc-scan2/pass2b.csv` (the 541,
180 s, dc27aec) and the lists below, made from pass 1 by `firmware/tools/scan2lists.py`.

**86,478 songs** (60,568 files; VBI 70,748, CIA 9,846, RSID 5,884). 87 gave no estimate:
16 of Rayden's 2SID tunes write only the second SID in their third song, the rest never
start in vsid (Bumble Bee, Cosmic Convoy, Karate Champ and a few others).

**Exact:** every song matched residfp-grue on both models, every cycle (86,391 x 2 in pass 1,
541 x 2 at 180 s in passes 2 and 2b).

### The load

Pass 1 ran d3c975a's pvcheck (the firmware before the night's fixes). CPU cycles per SID
cycle (budget 304), 6581 / 8580:

| | median | 99% | max |
|---|---|---|---|
| average | 244 / 260 | 252 / 268 | 350 / 366 |
| worst second | 245 / 261 | 258 / 274 | 386 / 395 |

93 songs fell more than 5 ms behind on one model or both. Nearly all were four kinds of
held voice, each a whole song or part on the exact code; each is now on a fast path, exact
everywhere, and played live on the U64's board (6581, and the 8580 where it mattered):

| Fixed in | The voice | Songs (worst, before) | Live after (core 0 busy max, bus lag) |
|---|---|---|---|
| a963603 noiseStill | noise combined, frequency 0, no test (Ryshka: $D1) | Ryshka (16 songs, 6.1 s behind), Zamzara v1 song 2 | 78-82%, lag 4-7 |
| d9c652a noiseDark | noise combined, output masked off, register refilled by a test bit each frame ($F3 / $F9) | JO's First Digi | 69%, lag 4 |
| 6ec6ac7 ring source | noise combined, test, ring, the ring source test-held too ($9E: init routines) | Jab's Hermanni (541 per SID cycle at the start), Deeper Underground, Dedication | 73-78%, lag 6-10 |
| dc27aec noise+pulse ring | noise+pulse, test, ring ($CC / $CF), frequency written each frame | Kanke Lakritsnapp (2.8 s), Indicator part 1 (1.7 s), Glitch Bitch (72 ms); 6581 only | 93%, 77%, 76%; lag 4-6 |

dc27aec also took Rotormusic 6 and 8Bit Goblin Preview (~30 ms behind before) under.

What's left after pass 2b (the 541 songs, 180 s, dc27aec): no second over budget on
either model (worst seconds 277 on the 6581, 293 on the 8580), 1 song more than 5 ms behind
on the 6581 and 5 on the 8580, only one more than 10 ms:

- **Lft's Scene Spirit** (8580: 13.6 ms; 6581: 9.4 ms): all three envelopes at the
  fastest rate (a step every 9 cycles), on the exact code a third of the batches, in
  bursts. Live on the 8580 for 184 s: core 0 84-89%, bus lag up to 83 of 1024, and the
  overload rule (the safety net) switched on 26 times, 21 of them at 180-184 s, the
  scan's heaviest second (no dropped words, 3 audio resyncs). The fix would be a shared
  run for the three envelopes (Fable's tip, not done).

  Recorded from the U64's audio stream (the board as the 8580 on the left, the real 8580
  on the right, 192 s): the same as the chip but for 7 audio resyncs, each a ~2 ms hold
  (the board's delay jumped from 2.1 to ~4 ms and drifted back over a few seconds; a faint
  tick at most). The rule switched on at 64 words behind, but the 2 ms audio ring runs dry
  at ~85: each resync came at a lag of 86-109. Now the rule switches on at 32 and off at 8
  (was 64 / 16): no resyncs in 200 s, the delay steady at 2.1-2.4 ms, the lag 62 at most,
  the rule on ~70 times in 180 s. The lean (release) build, recorded the same way: one
  resync in 200 s (at 69.8 s, lag 87, one of the old seven's places), the rule ~52 times
  in 180 s. What it changes is small: as an 8580 with the rule on
  (`pvcheck -8 -a`), the waveforms are identical and the envelope counters are off in
  0.01% of voice cycles, by one step at most.
- Mermaid's D'oh Ninjatracker (8580: 8.9 ms), the same envelopes in short bursts; the
  others (Randoom Ancient Stones, Never Mind note, Eye of Horus song 4) 7 ms or less, which
  the 1024-word bus ring takes.

### Reading the SID: `hvsc-scan2/sid-reads.csv` (2,057 songs)

Reads in 30 s, by kind. Dummy reads (the read an indexed store `STA $D400,X` makes before
it writes; 81,069 songs have them) are left out: the board answers them, but nothing uses
the value.

- **OSC3** ($D41B): 922 songs; 681 of them don't read ENV3. The most: Mac Gyver's Heart and
  Sabrina Remix (2,000,000 in 30 s: the log's cap), Deadbeat's Ring Ring Ring (1.8 M),
  Feekzoid's Jimi Digi (1.1 M).
- **ENV3** ($D41C): 440 songs; 199 don't read OSC3.
- **Pots** ($D419/$D41A): 18 songs, and only Christmas Music (songs 2-4, DEMOS) reads them
  without reading OSC3 and ENV3 too: the rest read the whole register file in a loop
  (Jazzman's Bluesbox, Nutcracker, Sorex's tunes). No tune needs paddles.
- **Write-only registers** ($D400-$D418): 1,023 songs, 309 of them 16 times or fewer (a
  register file copy, `LDA $D400,X`). The most: Bluesbox (1.27 M), Mahoney's Stereophonik
  2SID (393,000), Jammer's GubbLIITCH (262,144). On a real SID these return the last value
  written on the bus (fading); the board's register file answers the same.
- **Another chip's registers** (2SID/3SID): 6 songs (Stereophonik, Phobos' 2SID tunes,
  Timewarp Spheres).

### Samples: `hvsc-scan2/digi.csv` (2,888 songs)

Tags from the write rates in 30 s (not every tagged song plays samples all through):

- **$D418 samples** (`d418`, $D418 written 2,000 times a second or more): 2,639 songs; by
  the header 2,178 for the 6581, 321 for the 8580, 66 both, 74 unknown. The fastest:
  4-Mat's Glitchshifter (59,836 a second), Mahoney's We Are Demo tune 2 (52,284), ATOO's
  Living in a Box (39,242), Factor6's Beeporgy, Crosshatch.
- **Pulse width samples** (`pwm`, a pulse width register 2,000 times a second or more): 32
  songs: Sledged (141,295 a second), Stuart Taylor's Caized Music (21,227), Swallow's
  Wonderland XII Digi parts 1-4 and XI End (15,639, with test-bit samples too), Jeremy
  Thorne's Song Writer, Cyberbrain's Sverige, Voodoo People and Holy Maling, Street Tuff,
  Warp 8, Urs Heckmann, Danko Tomas' Ragga Run, Howlin Mad's Auriga, Crazy World 3.
- **Test-bit samples** (`testbit`, the test bit set 2,000 times a second or more): 223.
- **Frequency samples** (`freq`, a frequency register 4,000 times a second or more): 167.

### Band-pass: `hvsc-scan2/filter-bp.csv` (16,132 songs)

Songs with a voice routed through the filter in a mode with BP (BP, LP+BP, BP+HP, LP+BP+HP)
for 0.1 s or more of the 30, with the seconds in it, the largest resonance and every mode
used. By the header 3,369 for the 6581, 11,269 for the 8580, 221 both, 1,273 unknown;
10,688 have BP on half the time or more. Songs per mode (0.1 s or more): LP 39,982, LP+BP
11,961, HP 4,243, BP+HP 3,563, BP 2,865, LP+HP (notch) 2,630, LP+BP+HP 1,420.

### Not covered

- Only 30 s of each song, then 180 s of the 541: a heavy part later in a song that was
  light in its first 30 s isn't seen.
- The first SID's writes only go through pvcheck: a second or third SID's load isn't
  estimated (each PD-SID plays one).
- Multi-speed and RSID players run as vsid plays them (`-default`, PAL).
