/*
 * This file is part of residfp-grue (libresidfp in the VICE fork vice-gsync).
 *
 * Copyright 2026 Jarkko Lehti <grue74@users.noreply.github.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

/* The 8580 chip profiles: rows of { "name", "values", "description" }, the
 * values as "Resource=value;..." in VICE's resource names and units.
 * Included by ChipProfiles.cpp and by vice-gsync's sidfilterpresets.c (C):
 * keep the rows plain C. Fitted with vice-gsync's
 * vice/out/fitwork/filtertest/sid8580 tools (lpbp8580, res8580, lab program
 * 48, score8580 on the tunes); see its FORK-CHANGES "8580 chip profiles". */

    /* The default (user, 15 Dec 2026; every recorded chip since 18 Dec
     * 2026): the mean of the ten chips' values (chips 15, 23, 16, 20, 27,
     * 37-41: cutoff 500/500/516/552/500/445/510/545/440/465, resonance
     * 1000/1000/1000/770/1100/1060/1140/1110/990/1200, sample level
     * 40/41/31/33/25/15/27/-22/29/31; chips 15 and 23 share the "5092 grue"
     * row, their sample levels measured apart); switch DC the mean of the
     * three chips where it was measured (15/23/16: -205/-205/0). Up to then
     * "8580 average (5 chips)": 514/974/-137/34. Chip 39's sample level -22
     * pulls the mean from 30 to 25; 24 here, since 25 is chip 27's value
     * (VICE's settings-file migration tells a default from a saved value by
     * the value). */
    { "8580 average (10 chips)",
      "SidResid8580FilterCurve=497;SidResid8580Resonance=1037;"
      "SidResid8580SwitchDC=-137;SidResid8580SampleLevel=24",
      "The average of the ten recorded 8580R5s (grue's chips 15, 16 and 23, "
      "Rixa's and Trurl's seven): the default. Samples played through the "
      "volume register about 19 dB below a voice." },
    /* VICE-gsync 3.10-gsync-26's default: the model fitted to chips 15/23
     * with reSIDfp's sample level. */
    { "8580 model, reSIDfp sample level",
      "SidResid8580FilterCurve=500;SidResid8580Resonance=1000;"
      "SidResid8580SwitchDC=-205;SidResid8580SampleLevel=0",
      "The 8580 model as fitted to chips 15 and 23 (the default up to "
      "3.10-gsync-26), with reSIDfp's own volume-register sample level: "
      "samples about 13 dB below a voice, louder than on any measured 8580." },
    /* Chips 15 and 23 (grue's, the same batch: cutoff within 0.5 %, the same
     * resonance): the default cutoff, resonance and filter-switch DC were
     * fitted to them (by ear and on the tunes); measured: volume-register
     * samples -26/-27 dB re a voice (VICE's default -13). */
    { "8580R5 5092 grue",
      "SidResid8580FilterCurve=500;SidResid8580Resonance=1000;"
      "SidResid8580SwitchDC=-205;SidResid8580SampleLevel=40",
      "CSG 8580R5 5092 25 (two of grue's chips, the same batch): the chips the "
      "8580 model was fitted to; samples played through the volume register "
      "as quiet as on them (about 26 dB below a voice)." },
    /* Chip 16 (grue's): cutoff ~3 % below chips 15/23 (LP/BP noise crossing),
     * the filter-switch click of reSIDfp itself (5-8 dB louder than 15/23),
     * samples -22 dB. Tunes (Narzod, Doped Pigs, 4 takes) 2.043 -> 1.986. */
    { "8580R5 3488 grue",
      "SidResid8580FilterCurve=516;SidResid8580Resonance=1000;"
      "SidResid8580SwitchDC=0;SidResid8580SampleLevel=31",
      "MOS 8580R5 3488 25 (grue's): a slightly darker filter than the 5092s, "
      "a louder click when a voice is switched into the filter, samples about "
      "22 dB below a voice." },
    /* Chip 20 (Rixa's), from the SID test (V11): cutoff ~9.5 % below chips
     * 15/23, resonance (Q at res 15) 0.77 of theirs, samples -23 dB. Its
     * filter-switch click is not measured (chips 15/23's). */
    { "8580R5 0689 Rixa",
      "SidResid8580FilterCurve=552;SidResid8580Resonance=770;"
      "SidResid8580SwitchDC=-205;SidResid8580SampleLevel=33",
      "MOS 8580R5 0689 25 (Rixa's): the darkest measured 8580 filter and the "
      "softest resonance; samples about 23 dB below a voice." },
    /* Chip 27 (Trurl's), from the SID test (V12): cutoff as chips 15/23,
     * resonance 1.10 of theirs, samples -19 dB (the loudest measured). */
    { "8580R5 1489 Trurl",
      "SidResid8580FilterCurve=500;SidResid8580Resonance=1100;"
      "SidResid8580SwitchDC=-205;SidResid8580SampleLevel=25",
      "8580R5 1489 25 47 (Trurl's): a little more resonance than the 5092s; "
      "samples about 19 dB below a voice." },
    /* Chip 37 (Trurl's), from the SID test (V13): LP/BP cutoff ~10 % above
     * chips 15/23 at every FC (the brightest measured 8580), Q at res 15
     * 1.06 of chip 15's, samples -16 dB. Switch DC not measured. */
    { "8580R5 4587 Trurl",
      "SidResid8580FilterCurve=445;SidResid8580Resonance=1060;"
      "SidResid8580SwitchDC=-205;SidResid8580SampleLevel=15",
      "MOS 8580R5 4587 25 (Trurl's): the brightest measured 8580 filter, a "
      "little more resonance than the 5092s; samples about 16 dB below a "
      "voice." },
    /* Chip 38 (Trurl's, C64C), from the SID test (V13): cutoff as chips
     * 15/23, Q at res 15 1.14 of chip 15's (it falls less with FC), samples -19.5 dB. */
    { "8580R5 3987 Trurl",
      "SidResid8580FilterCurve=510;SidResid8580Resonance=1140;"
      "SidResid8580SwitchDC=-205;SidResid8580SampleLevel=27",
      "MOS 8580R5 3987 25 (Trurl's): the cutoff of the 5092s and a "
      "strong resonance; samples about 19 dB below a voice." },
    /* Chip 39 (Trurl's, C64C), from the SID test (V13): cutoff ~8 % below
     * chips 15/23, Q at res 15 1.11 of chip 15's, and volume-register
     * samples at -10 dB re a voice: louder than reSIDfp's own 8580 (-13)
     * and 6-17 dB louder than the other measured 8580s, hence the negative
     * sample level. */
    { "8580R5 4388 Trurl",
      "SidResid8580FilterCurve=545;SidResid8580Resonance=1110;"
      "SidResid8580SwitchDC=-205;SidResid8580SampleLevel=-22",
      "MOS 8580R5 4388 25 (Trurl's): an 8580 that plays samples - "
      "volume-register samples only about 10 dB below a voice, louder than "
      "on any other measured 8580; a slightly dark filter." },
    /* Chip 40 (Trurl's, C64G), from the SID test (V13): LP/BP cutoff ~11 %
     * above chips 15/23 (like chip 37), Q at res 15 0.99 of chip 15's (res
     * 15 also lowers its cutoff ~7 %, not modelled), samples -20.4 dB. */
    { "8580R5 2187 Trurl",
      "SidResid8580FilterCurve=440;SidResid8580Resonance=990;"
      "SidResid8580SwitchDC=-205;SidResid8580SampleLevel=29",
      "MOS 8580R5 2187 25 (Trurl's): a bright filter like the 4587, the "
      "resonance of the 5092s; samples about 20 dB below a voice." },
    /* Chip 41 (Trurl's, C64C), from the SID test (V13): LP/BP cutoff ~6 %
     * above chips 15/23, Q at res 15 1.20 of chip 15's (the most measured;
     * res 15 also lowers its cutoff ~4 %, not modelled), samples -20.9 dB. */
    { "8580R5 3691 Trurl",
      "SidResid8580FilterCurve=465;SidResid8580Resonance=1200;"
      "SidResid8580SwitchDC=-205;SidResid8580SampleLevel=31",
      "CSG 8580R5 3691 25 (Trurl's): a slightly bright filter with the "
      "strongest measured resonance; samples about 21 dB below a voice." },
