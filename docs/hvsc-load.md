# HVSC load scan

Which tunes work core 0 hardest? `firmware/tools/hvscscan.py` played every song in HVSC
(86,833 songs, BASIC tunes left out; done 2026-12-20) in VICE's vsid for 20 s and counted
the SID writes. Then it ran the dump through `pvcheck` for an estimate of core 0's cost.
The results are in `hvsc-load.csv.gz` (one row per song):

| Column | Meaning |
|---|---|
| `kind` | `VBI` (one call per frame), `CIA` (a timer of its own), `RSID` |
| `model` | the header's SID model (`?`: not given) |
| `writes_s` | the first SID's writes per second |
| `peak20` | the most writes in a 20 ms window |
| `testbit_s` | control writes with the test bit set (sample players) |
| `vol_s` | `$D418` writes (4-bit samples) |
| `other` | writes to a second or third SID |
| `est`, `est_peak` | pvcheck's cost estimate, average and worst 20 ms (CPU cycles per SID cycle) |

`est` is only a ranking. Its constants predate the 2026-12-19 speedups and leave out the
fixed overhead. It also misses what makes a tune expensive on the board: Warped Speeds
ranks 6th by `est_peak` but is the only tune that overloads the board. Check candidates on
the board, not by the estimate.

## Summary

- 70,748 VBI, 9,846 CIA and 6,239 RSID songs; 25,338 write at 1,000/s or more and 2,357 at
  5,000/s or more.
- Most writes: Sledged (141,000/s), Big Ben song 3 (132,000/s), Justinblue tune 6, Tekno and
  Jungle (94,000/s each). All of them play.
- Only 33 songs have `est_peak` 340 or more. All of the top 30 have now been played on the
  board: ranks 1-14 first, then ranks 15-30 on 2026-12-20 (below). One of those, YeyuyS,
  stalled and is fixed in d3c975a.

## Live on the board (U64, picosid in socket 1)

Core 0's load (100%: 304 CPU cycles per SID cycle at 300 MHz); firmware of 2026-12-19/20.
The heaviest five again with 8f122c7 (2026-12-20): Sledged 91.9 / 93.1, Jungle 76.5,
Justinblue tune 6 79.3, Tekno 79.0, Warped Speeds 82.3 / 88.7, all exact.

| Tune | Model | Busy avg / max % |
|---|---|---|
| Sledged | 6581 | 95.5 / 97.4 |
| Jungle | 6581 | 95.2 / 97.5 |
| Transwarp | 6581 | 87.4 |
| Warpzone song 6 | 6581 | 78.6 / 79.8 |
| Glitchshifter | 6581 | 78.3 |
| Never Mind | 6581 | 77 |
| Rat Splat song 8 | 6581 | 75.4 / 78.4 |
| Entertainer | 6581 | 74.3 |
| Grid | 6581 | 74 |
| Fat 6 | 6581 | 73.9 |
| Interior X-Mas song 5 | 6581 | 73.5 |
| We Are Demo 2 | 6581 | 73.2 |
| Big Ben song 3 | 6581 | 64.6 / 86 |
| Justinblue tune 6 | 8580 | 98.2 / 99.4 |
| Tekno | 8580 | 97.9 / 99.4 |
| Saci | 8580 | 86.6 / 89.4 |
| Travelling Man | 8580 | 81 |
| Jeroen's Piece | 8580 | 80.5 |
| Axel F | 8580 | 78.4 |
| Another 1 | 8580 | 77.8 |
| Dolannes | 8580 | 76.9 / 77.9 |
| Chai Mai | 8580 | 75.9 |
| Storm of Sound | 8580 | 71.5 |
| Gemba | 8580 | 62-85 |
| **Warped Speeds** (Jammer) | 8580 | 92-98 with the overload rule (36e0af0); before it **100: fell behind** (bus lag ~1000/1024, audio resyncs) |

None dropped bus writes except Warped Speeds, before the overload rule.

Ranks 15-30 (2026-12-20, 8f122c7; busy avg / max %):

| Tune | Model | Busy avg / max % |
|---|---|---|
| That's the Wave It Is | 6581 | 72.9 / 73.6 (one spike at the start, see below) |
| Renegade song 5 | 6581 | 72.4 / 73.2 |
| Gunstar song 9 | 6581 | 75.3 / 78.7 |
| **YeyuyS** (Josstintimberlake) | 6581 | 76.4 / 88.1: **fell behind** (bus lag 997, 249 audio resyncs, 17 overloads); fixed in d3c975a: 75.0 / 83.9, lag 47 |
| D.H. Lawrence Demo | 6581 | 74.1 / 75.8 |
| Gunstar song 10 | 6581 | 71.5 / 73.7 |
| God Rest You | 6581 | 71.9 / 73.2 |
| First Try PSX | 6581 | 71.1 / 71.7 |
| Fat Complete 2 | 6581 | 74.0 / 75.9 |
| Test song 1 | 6581 | 72.6 / 73.5 |
| Test song 2 | 6581 | 72.4 / 73.8 |
| Fruitbank song 4 | 6581 | 60.8 / 74.8 |
| Fruitbank song 1 | 6581 | 71.9 / 73.2 |
| Blue Monday (Roosta) | 6581 | 73.5 / 75.9 |
| Classic Tour | 8580 | 77.5 / 79.7 |
| Film 85 | 8580 | 76.7 / 77.9 |

- YeyuyS rings voice 1 from voice 3 while voice 3 plays a combined sawtooth (on the 6581
  its output pulls its accumulator's MSB down). The batch code couldn't work voice 1 out
  ahead and ran every such batch cycle by cycle. The scan's estimate (from the PC) didn't
  show it. Since d3c975a voice 3 goes first in those batches.
- That's the Wave It Is: one spike right after the U64 loads it (bus lag 211-281, 1
  overload), the same on 36e0af0 (twice). After that, 73% and lag 6. Not fixed.

## Warped Speeds

The tune runs fast envelopes (attack and release at the shortest rates, exponential period
1) on two voices together with the test bit, combined waveforms and about 28,000 writes per
second. On the board's bench (2 s from 11 s, as an 8580, normal build) core 0 needs:

| Firmware | CPU cycles per SID cycle |
|---|---|
| a47ad77 | 351.3 |
| ce6d6f0 (the rate-match batch in closed form) | 331.6 |

The budget is 304. The heaviest part is at 16-18 s (348.4 with ce6d6f0). Since 36e0af0 the
tune plays: locked combined noise skips its shifts and frozen envelopes sleep (both
bit-exact; 303.8), and while core 0 is behind, the overload rule takes the envelope steps
without their pipeline delays (277.8; the envelope counter off by 1 at most). Live in 8580
mode: bus lag at most ~115, no audio resyncs. Since 8f122c7 (moving envelopes sleep too, bit-exact)
the bench needs 266.1 and the tune plays live at 82% busy with the overload rule never on.
`docs/next-steps.md` has the details.

## Rerunning

    python firmware/tools/hvscscan.py <HVSC root> hvsc-load.csv --jobs 24 --work <dir>

It needs VICE's `vsid.exe` (`--vsid`) and a host `pvcheck.exe` (`--pvcheck`, default
`firmware/host/build`). The scan is resumable (songs already in the CSV are skipped), and
the CIA and RSID songs go first. The last 18,000 songs took 45 minutes on 24 threads.
