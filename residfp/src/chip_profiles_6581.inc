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

/* The 6581 chip profiles: rows of { "name", "values" }, the values as
 * "Resource=value;..." in VICE's resource names and units. A value a row
 * doesn't name is stock reSIDfp's (ChipProfiles.cpp parses them like VICE).
 * Included by ChipProfiles.cpp and by vice-gsync's sidfilterpresets.c (C):
 * keep the rows plain C. Each one is a real chip, fitted with vice-gsync's
 * fit tools (vice/out/fitwork) to its recording of the frame-exact SID test
 * program; the comments say how. Stock reSIDfp itself is not a row. */

    /* An average 6581 (11 Dec 2026; every recorded chip since 18 Dec 2026):
     * not one chip but the 22 working 6581s recorded with the frame-exact
     * test (grue's, Trurl's and Rixa's: chips 2-6, 9-13, 18, 19, 21, 24-26,
     * 28-33; chip 28 by its C64 take with the normal 470 pF caps; chips 7 and
     * 8, oscillating and latching, and the five with broken filters left
     * out). The cutoff map is fitted to the average chip's cutoff curve: for
     * every cutoff frequency 1.2-11 kHz the mean FC setting at which the
     * chips reach it (LP/HP noise crossing, as Antti Lankila measured his
     * curves); error 0.04 octaves. The average chip reaches 2/4/8 kHz at FC
     * 687/837/1023, stock reSIDfp at 488/638/875: stock is brighter than 15
     * of the 22 chips. Every other setting is the median of the 22 chips'
     * profiles (the SX-64 row of chip 28 left out), except two moved a little
     * (SummerShift 6 -> -94, ResonanceQ 1022 -> 978/979) because the plain
     * medians dropped two lead notes of the test's music part an octave
     * (-33 / -28 dB re the note, healthy chips -44 or lower): now -52 dB or
     * lower, Wizball #4 -39.4 dB (real chips -39.2). DAC saturation off, as
     * fitted. Five values then moved by 1 (ResonanceQ, VoiceRange, OpampGain,
     * K3, K8) so that none equals a chip profile's: VICE's settings-file
     * migration tells a default from a saved value by the value. Up to then
     * "6581 average (16 chips)" (16 chips, error 0.065).
     * 1 Jan 2027: back to SummerShift 6, because -94 put the levels of $D418
     * samples with routed voices 16 % off two real chips (now 4 %); the lead
     * notes stay clean with VoiceRange 1660 (-48.7 dB, Wizball #4 -38.9) and
     * MixerSpread 1000 (as the two chips measured); cutoff map refitted,
     * error 0.055. The three group averages: MixerSpread 1000, 1000, 850. */
    { "6581 average (22 chips)",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=642;"
      "SidResid6581DacRatio=2213;SidResid6581Snake=993;"
      "SidResid6581OpampGain=891;SidResid6581ResonanceQ=979;"
      "SidResid6581WaveOffset=1524;SidResid6581VoiceRange=1660;"
      "SidResid6581SummerSpread=1704;SidResid6581SummerShift=6;"
      "SidResid6581MixerSpread=1000;"
      "SidResid6581CurveK0=484;SidResid6581CurveK1=492;"
      "SidResid6581CurveK2=68;SidResid6581CurveK3=-238;"
      "SidResid6581CurveK4=-396;SidResid6581CurveK5=-436;"
      "SidResid6581CurveK6=-538;SidResid6581CurveK7=-38;"
      "SidResid6581CurveK8=-217;SidResid6581DacSlope=1828;"
      "SidResid6581VthOffset=1;SidResid6581DacSaturation=0" },
    /* Retired on 10 Dec 2026 (after v3.10-gsync-21): the eight profiles fitted
     * to music alone, before the test program ("6581R3", "6581R3 Spijkerhoek",
     * "6581R3 (5 tunes)", "6581R3 Wizball", "6581R4", "6581R4 Barbarian",
     * "6581R4 Hard Track", "6581R4 Distorted"), and the first fits of the
     * five chips that were refitted later. Those refits were called
     * "... map" up to gsync-21 and have the plain name now. Every retired
     * profile is still an XML file to import (sidtest page, and the gsync-21
     * sources). */
    /* A real MOS 6581 1283; KOREA AH112716 (chip 3 of the fork's test
     * recordings, grue's chip, recorded on an Ultimate 64), 2026-12-03: fitted
     * to the frame-exact filter test. Filter test 4.05 -> 1.75 dB; six tunes
     * recorded on the chip, not used in the fit, 3.68 -> 2.59 dB (reSIDfp
     * default -> this). */
    /* The same chip with its cutoff map (filter range, snake, curve knots) refitted
     * on 7 Dec 2026 to the cutoff at resonance 0 and the resonance-15 sweeps of a
     * warm test v10 recording; everything else as the first fit. Warm tunes
     * (17, Dune left out) 2.511 -> 2.456.
     * 11 Dec 2026: refitted with the least-squares fitter (all settings at
     * once, octave-drop checks in its model) to the warm test program 15
     * recording: test error 0.135 -> 0.085 (drive 0.23 -> 0.09), Wizball
     * still clean, no octave drops the chip does not have. Warm tunes
     * 3.289 -> 3.148, better on 17 of 18 (BMX 2.14 -> 1.83, Dune 3.66 ->
     * 3.26, Wizball 3.24 -> 2.89). The DAC slope is at its limit (2000). */
    /* 11 Dec 2026: refitted with the least-squares fitter to the test v12
     * recording (all settings at once): test error 0.114 -> 0.085 (with the music part), tunes on this chip
     * 3.15 -> 2.52 (Alien 16.3 -> 5.5). */
    { "6581 1283 grue",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=671;"
      "SidResid6581DacRatio=2288;SidResid6581Snake=971;"
      "SidResid6581OpampGain=843;SidResid6581ResonanceQ=1058;"
      "SidResid6581WaveOffset=1376;SidResid6581VoiceRange=1404;"
      "SidResid6581SummerSpread=1679;SidResid6581SummerShift=-1;"
      "SidResid6581MixerSpread=638;SidResid6581CurveK0=574;"
      "SidResid6581CurveK1=128;SidResid6581CurveK2=-130;"
      "SidResid6581CurveK3=-431;SidResid6581CurveK4=-581;"
      "SidResid6581CurveK5=-763;SidResid6581CurveK6=-720;"
      "SidResid6581CurveK7=-604;SidResid6581CurveK8=754;"
      "SidResid6581DacSlope=2000;SidResid6581VthOffset=-95;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581 23/83; KOREA AH215709 (chip 4 of the fork's test
     * recordings, grue's chip, recorded on an Ultimate 64), 2026-12-03: fitted
     * to the frame-exact filter test. Filter test 5.30 -> 1.90 dB; six tunes
     * recorded on the chip, not used in the fit, 4.85 -> 3.17 dB (reSIDfp
     * default -> this). */
    /* 11 Dec 2026: refitted with the least-squares fitter to the test v12
     * recording (all settings at once): test error 0.259 -> 0.156, tunes on this chip 2.73 -> 2.63 (Wizball
     * 3.41 -> 2.84): it now drops an octave on the same lead notes as the
     * real chip does. */
    { "6581 2383 grue",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=612;"
      "SidResid6581DacRatio=2263;SidResid6581Snake=1010;"
      "SidResid6581OpampGain=871;SidResid6581ResonanceQ=978;"
      "SidResid6581WaveOffset=1738;SidResid6581VoiceRange=1758;"
      "SidResid6581SummerSpread=1619;SidResid6581SummerShift=173;"
      "SidResid6581MixerSpread=538;SidResid6581CurveK0=419;"
      "SidResid6581CurveK1=161;SidResid6581CurveK2=53;SidResid6581CurveK3=-139;"
      "SidResid6581CurveK4=-228;SidResid6581CurveK5=-298;"
      "SidResid6581CurveK6=-9;SidResid6581CurveK7=1000;"
      "SidResid6581CurveK8=-762;SidResid6581DacSlope=1823;"
      "SidResid6581VthOffset=50;SidResid6581DacSaturation=0" },
    /* A real MOS 6581 3284; THAILAND TH285562 (chip 5 of the fork's test
     * recordings, grue's chip, recorded on an Ultimate 64), 2026-12-03: fitted
     * to the frame-exact filter test. Filter test 4.87 -> 1.75 dB; six tunes
     * recorded on the chip, not used in the fit, 4.01 -> 2.62 dB (reSIDfp
     * default -> this). */
    /* 11 Dec 2026: refitted with the least-squares fitter to the test v12
     * recording (all settings at once): test error 0.226 -> 0.082, tunes on this chip 2.61 -> 2.47. */
    { "6581 3284 grue",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=592;"
      "SidResid6581Snake=918;SidResid6581OpampGain=916;"
      "SidResid6581ResonanceQ=990;SidResid6581WaveOffset=1075;"
      "SidResid6581VoiceRange=1600;SidResid6581SummerSpread=1435;"
      "SidResid6581SummerShift=6;SidResid6581MixerSpread=699;"
      "SidResid6581CurveK0=430;SidResid6581CurveK1=207;SidResid6581CurveK2=-54;"
      "SidResid6581CurveK3=-256;SidResid6581CurveK4=-391;"
      "SidResid6581CurveK5=-386;SidResid6581CurveK6=-328;"
      "SidResid6581CurveK7=576;SidResid6581CurveK8=992;"
      "SidResid6581DacSlope=1743;SidResid6581VthOffset=-200;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581 3384; TAIWAN GH315165 (chip 9 of the fork's test
     * recordings, grue's chip, recorded on an Ultimate 64), 2026-12-03: fitted
     * to the frame-exact filter test. Filter test 4.15 -> 1.83 dB; six tunes
     * recorded on the chip, not used in the fit, 4.39 -> 2.90 dB (reSIDfp
     * default -> this). */
    /* 11 Dec 2026: refitted with the least-squares fitter to the test v12
     * recording (all settings at once): test error 0.180 -> 0.106, tunes on this chip 2.77 -> 2.54. */
    { "6581 3384 grue",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=651;"
      "SidResid6581DacRatio=2188;SidResid6581Snake=872;"
      "SidResid6581OpampGain=910;SidResid6581ResonanceQ=916;"
      "SidResid6581WaveOffset=1451;SidResid6581VoiceRange=1759;"
      "SidResid6581SummerSpread=1862;SidResid6581SummerShift=7;"
      "SidResid6581MixerSpread=1006;SidResid6581CurveK0=329;"
      "SidResid6581CurveK1=145;SidResid6581CurveK2=1;SidResid6581CurveK3=-283;"
      "SidResid6581CurveK4=-444;SidResid6581CurveK5=-538;"
      "SidResid6581CurveK6=-506;SidResid6581CurveK7=877;"
      "SidResid6581CurveK8=-1000;SidResid6581DacSlope=1916;"
      "SidResid6581VthOffset=15;SidResid6581DacSaturation=0" },
    /* A real MOS 6581 3484; TAIWAN GH331166 2 (chip 10 of the fork's test
     * recordings, grue's chip, recorded on an Ultimate 64), 2026-12-03: fitted
     * to the frame-exact filter test. Filter test 10.31 -> 2.12 dB; six tunes
     * recorded on the chip, not used in the fit, 7.03 -> 3.11 dB (reSIDfp
     * default -> this). */
    /* 11 Dec 2026: refitted with the least-squares fitter to the test v12
     * recording (all settings at once): test error 0.162 -> 0.099, tunes on this chip 3.12 -> 2.98. */
    { "6581 3484 grue",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=693;"
      "SidResid6581DacRatio=2038;SidResid6581Snake=734;"
      "SidResid6581OpampGain=818;SidResid6581ResonanceQ=1148;"
      "SidResid6581WaveOffset=1557;SidResid6581VoiceRange=1503;"
      "SidResid6581SummerSpread=1729;SidResid6581SummerShift=-3;"
      "SidResid6581MixerSpread=574;SidResid6581CurveK0=327;"
      "SidResid6581CurveK1=422;SidResid6581CurveK2=93;SidResid6581CurveK3=-146;"
      "SidResid6581CurveK4=-436;SidResid6581CurveK5=-637;"
      "SidResid6581CurveK6=-775;SidResid6581CurveK7=-464;"
      "SidResid6581CurveK8=800;SidResid6581DacSlope=1960;"
      "SidResid6581VthOffset=260;SidResid6581DacSaturation=0" },
    /* A real MOS 6581 0784 (Korea; chip 18 of the fork's test recordings,
     * recorded by Trurl on his C64, board 250407 rev C), 2026-12-03:
     * fitted to the frame-exact filter test. A very dark chip: the cutoff
     * stays at ~260 Hz up to FC ~600 and reaches 2 kHz only at FC ~1150, yet
     * rises to ~19 kHz at the top; the profile tops out near 16 kHz (the
     * same chip as Antti Lankila's 2008 "6581 0784" cutoff curve, which it
     * follows closely). Built on the 1983-85
     * chips' shared circuit, Vth +200 mV, FilterRange 700 with the snake
     * compensating, no waveform DAC saturation. Filter test 8.96 -> 1.91 dB;
     * the chip's real Alien (Paul Clansey), not used in the fit,
     * 9.68 -> 5.52 dB (reSIDfp default -> this) */
    /* Refitted on 17 Dec 2026 to Trurl's SID TEST V13 recording of the same
     * chip (same C64) with the least-squares fitter, octave-drop terms in its
     * model: test error 0.265 -> 0.162; the real Alien, not used in the fit,
     * 5.37 -> 5.01 (released -> this); V13 lead undertone and Wizball as the
     * chip (worst -47 / -39 dB). */
    { "6581 0784 Trurl",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=696;"
      "SidResid6581DacRatio=2288;SidResid6581DacSlope=1895;"
      "SidResid6581VthOffset=200;SidResid6581Snake=725;SidResid6581OpampGain=876;"
      "SidResid6581ResonanceQ=1249;SidResid6581WaveOffset=1622;"
      "SidResid6581VoiceRange=1725;SidResid6581SummerSpread=1696;"
      "SidResid6581SummerShift=-1;SidResid6581MixerSpread=805;"
      "SidResid6581CurveK0=795;SidResid6581CurveK1=15;SidResid6581CurveK2=-211;"
      "SidResid6581CurveK3=-216;SidResid6581CurveK4=-289;SidResid6581CurveK5=-550;"
      "SidResid6581CurveK6=-580;SidResid6581CurveK7=-283;SidResid6581CurveK8=788;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581 CBM 1185; KOREA AH425575 3 (chip 6 of the fork's test
     * recordings, grue's chip, recorded on an Ultimate 64), 2026-12-03: fitted
     * to the frame-exact filter test. Filter test 5.33 -> 1.93 dB; six tunes
     * recorded on the chip, not used in the fit, 4.43 -> 2.33 dB (reSIDfp
     * default -> this). */
    /* The same chip refitted on 8 Dec 2026: the cutoff map (snake, curve knots),
     * the drive (voice range, summer spread) and the mixer spread (mixed filter
     * modes, test program 18) together, to a warm test v10 recording; approved
     * by ear. Warm tunes (18) 2.289 -> 2.095 against the first fit, better
     * on 17 (Game Over 1.85 -> 1.28, Dune 2.60 -> 2.11, Wizball 2.81 -> 2.45,
     * Gloria 2.31 -> 2.01; 4-Mat's Filter 3.00 -> 3.18). */
    { "6581 1185 grue",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=700;SidResid6581DacRatio=2238;"
      "SidResid6581Snake=1164;SidResid6581OpampGain=909;SidResid6581ResonanceQ=1195;"
      "SidResid6581WaveOffset=1600;SidResid6581VoiceRange=1703;"
      "SidResid6581SummerSpread=1688;SidResid6581MixerSpread=1000;"
      "SidResid6581CurveK0=425;SidResid6581CurveK1=149;"
      "SidResid6581CurveK2=-127;SidResid6581CurveK3=-365;SidResid6581CurveK4=-528;"
      "SidResid6581CurveK5=-679;SidResid6581CurveK6=-755;SidResid6581CurveK7=1000;"
      "SidResid6581CurveK8=1000;SidResid6581DacSlope=1839;SidResid6581VthOffset=-220;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581 CBM 2185; KOREA AH195852 3 (chip 11 of the fork's test
     * recordings, grue's chip, recorded on an Ultimate 64), 2026-12-03: the
     * 1983-85 chips' shared circuit fit with this chip's own values. Filter test
     * 4.86 -> 2.30 dB; six tunes recorded on the chip, not used in the fit, 4.51
     * -> 2.67 dB (reSIDfp default -> this). */
    /* The same chip with its cutoff map (snake, curve knots) refitted on 7 Dec
     * 2026 to the cutoff at resonance 0 and the resonance-15 sweeps of a warm test
     * v10 recording; everything else as the first fit. Warm tunes (17, Dune
     * left out) 2.673 -> 2.512 (BMX 1.84 -> 1.75, Hard Track 2.93 -> 2.24).
     * 11 Dec 2026: refitted with the least-squares fitter (all settings at
     * once, octave-drop checks in its model): test error 0.179 -> 0.120,
     * Wizball's octave-drop term 0.154 -> 0, no octave drops the chip does
     * not have. Warm tunes 3.159 -> 3.147, better on 12 of 18 (Gloria 2.70
     * -> 2.53, Wizball 2.73 -> 2.64). Fitting on to 0.101 (more drive)
     * made the tunes worse (3.198), so it stops here. Knot K7 at its limit
     * (+1000). */
    /* 12 Dec 2026: refitted with the least-squares fitter to the test v12
     * recording (all settings at once): test error 0.120 -> 0.106, tunes
     * on this chip even (3.147 -> 3.149; without Alien 2.269 -> 2.260),
     * Wizball and its octave check unchanged. (First judged worse on 11 Dec: the Wizball tune score
     * was broken that night, fixed 12 Dec.) */
    { "6581 2185 grue",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=297;"
      "SidResid6581DacRatio=2238;SidResid6581Snake=1712;"
      "SidResid6581OpampGain=871;SidResid6581ResonanceQ=1004;"
      "SidResid6581WaveOffset=1671;SidResid6581VoiceRange=1750;"
      "SidResid6581SummerSpread=1561;SidResid6581SummerShift=-11;"
      "SidResid6581MixerSpread=228;SidResid6581CurveK0=345;"
      "SidResid6581CurveK1=-47;SidResid6581CurveK2=-254;"
      "SidResid6581CurveK3=-525;SidResid6581CurveK4=-612;"
      "SidResid6581CurveK5=-536;SidResid6581CurveK6=354;"
      "SidResid6581CurveK7=1000;SidResid6581CurveK8=-141;"
      "SidResid6581DacSlope=1997;SidResid6581VthOffset=-80;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581 0586 (chip 19 of the fork's test recordings, recorded by
     * Rixa), 2026-12-03: fitted to the frame-exact filter test. Filter test 5.05
     * -> 1.84 dB (reSIDfp default -> this). */
    /* The same chip with its cutoff map (snake, curve knots) refitted on 7 Dec
     * 2026 to Rixa's test v10 recording (SIDFX, PAL C64 250425): cutoff error at
     * resonance 0 0.17 -> 0.05 octaves, resonance-15 sweeps as before; everything
     * else as the first fit.
     * 11 Dec 2026: refitted with the least-squares fitter (all settings at
     * once, octave-drop checks in its model): test error 0.161 -> 0.104
     * (bandpass and drive), Wizball still clean, no octave drops the chip
     * does not have. Rixa's two tune recordings of the chip: Gloria 2.62 ->
     * 2.38, 4mat 4.08 -> 3.66. Knot K7 at its limit (-1000) as before. */
    /* 17 Dec 2026: refitted to Rixa's SID TEST V13 recording of the chip (same
     * board, 30 minutes warm): test error 0.155 -> 0.100, the V13 lead
     * undertone and Wizball clean. Rixa's three tune recordings even (mean
     * 3.451 -> 3.456: Gloria 2.55 -> 2.64, 4mat 4.04 -> 3.96, Wizball 3.76). */
    { "6581 0586 Rixa",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=649;"
      "SidResid6581DacRatio=2213;SidResid6581DacSlope=1869;"
      "SidResid6581VthOffset=20;SidResid6581Snake=852;SidResid6581OpampGain=843;"
      "SidResid6581ResonanceQ=944;SidResid6581WaveOffset=1633;"
      "SidResid6581VoiceRange=1531;SidResid6581SummerSpread=2000;"
      "SidResid6581SummerShift=79;SidResid6581MixerSpread=702;"
      "SidResid6581CurveK0=546;SidResid6581CurveK1=259;SidResid6581CurveK2=101;"
      "SidResid6581CurveK3=-179;SidResid6581CurveK4=-371;SidResid6581CurveK5=-602;"
      "SidResid6581CurveK6=-780;SidResid6581CurveK7=-798;SidResid6581CurveK8=-949;"
      "SidResid6581DacSaturation=0" },
    /* A real 6581R3 4885, the rest of the markings painted over (chip 21 of
     * the fork's test recordings, recorded by Rixa in a PAL C128),
     * 2026-12-04: fitted to the frame-exact filter test. Filter test 6.49
     * -> 1.99 dB (reSIDfp default -> this). */
    /* 11 Dec 2026: refitted with the least-squares fitter to the test v12
     * recording (all settings at once): test error 0.199 -> 0.110, Wizball clean. No tune recordings. */
    /* 17 Dec 2026: refitted to Rixa's SID TEST V13 recording of the chip (same
     * C128) with the least-squares fitter, octave-drop terms in its model:
     * test error 0.155 -> 0.149; Rixa's Gloria, not used in the fit,
     * 2.96 -> 2.66; the V13 lead keeps the chip's one octave-drop note
     * (-37 dB, chip -36.5), Wizball clean. */
    { "6581R3 4885 Rixa",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=620;"
      "SidResid6581DacRatio=2213;SidResid6581DacSlope=1971;"
      "SidResid6581VthOffset=120;SidResid6581Snake=901;SidResid6581OpampGain=845;"
      "SidResid6581ResonanceQ=1093;SidResid6581WaveOffset=1728;"
      "SidResid6581VoiceRange=1543;SidResid6581SummerSpread=2000;"
      "SidResid6581SummerShift=86;SidResid6581MixerSpread=630;"
      "SidResid6581CurveK0=692;SidResid6581CurveK1=404;SidResid6581CurveK2=184;"
      "SidResid6581CurveK3=-102;SidResid6581CurveK4=-288;SidResid6581CurveK5=-437;"
      "SidResid6581CurveK6=-302;SidResid6581CurveK7=683;SidResid6581CurveK8=-690;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581R3 4885; KOREA AH457861 HC-30 (chip 2 of the fork's test
     * recordings, grue's chip, recorded on an Ultimate 64), 2026-12-03: fitted
     * to the frame-exact filter test. Filter test 5.02 -> 1.77 dB; six tunes
     * recorded on the chip, not used in the fit, 4.64 -> 2.86 dB (reSIDfp
     * default -> this). */
    /* 11 Dec 2026: refitted with the least-squares fitter to the test v12
     * recording (all settings at once): test error 0.198 -> 0.110, tunes on this chip 2.58 -> 2.54 (mixed: Dune,
     * Game Over better, Gloria worse), octave drops close to the chip. */
    { "6581R3 4885 grue",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=693;"
      "SidResid6581DacRatio=2226;SidResid6581Snake=935;"
      "SidResid6581OpampGain=905;SidResid6581ResonanceQ=1060;"
      "SidResid6581WaveOffset=1593;SidResid6581VoiceRange=1413;"
      "SidResid6581SummerSpread=1908;SidResid6581SummerShift=1;"
      "SidResid6581MixerSpread=560;SidResid6581CurveK0=411;"
      "SidResid6581CurveK1=326;SidResid6581CurveK2=120;"
      "SidResid6581CurveK3=-149;SidResid6581CurveK4=-303;"
      "SidResid6581CurveK5=-451;SidResid6581CurveK6=-423;"
      "SidResid6581CurveK7=-502;SidResid6581CurveK8=-696;"
      "SidResid6581DacSlope=1833;SidResid6581VthOffset=20;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581R3 0686; HONG KONG HH021863 HC-30 (chip 12 of the fork's
     * test recordings, grue's chip, recorded on an Ultimate 64), 2026-12-03: the
     * 1983-85 chips' shared circuit fit with this chip's own values. Filter test
     * 6.75 -> 3.44 dB; six tunes recorded on the chip, not used in the fit, 4.71
     * -> 2.87 dB (reSIDfp default -> this). */
    /* 11 Dec 2026: refitted with the least-squares fitter to the test v12
     * recording (all settings at once): test error 0.168 -> 0.069, tunes on this chip 2.86 -> 2.52, one
     * false octave row gone. */
    { "6581R3 0686 grue",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=643;"
      "SidResid6581DacRatio=2238;SidResid6581Snake=1198;"
      "SidResid6581OpampGain=922;SidResid6581ResonanceQ=995;"
      "SidResid6581WaveOffset=785;SidResid6581VoiceRange=1285;"
      "SidResid6581SummerSpread=1034;SidResid6581SummerShift=19;"
      "SidResid6581MixerSpread=466;SidResid6581CurveK0=166;"
      "SidResid6581CurveK1=-9;SidResid6581CurveK2=-191;"
      "SidResid6581CurveK3=-326;SidResid6581CurveK4=-390;"
      "SidResid6581CurveK5=-417;SidResid6581CurveK6=-489;"
      "SidResid6581CurveK7=-541;SidResid6581CurveK8=1000;"
      "SidResid6581DacSlope=1553;SidResid6581VthOffset=-390;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581R4AR 3488 (chip 13 of the fork's test recordings, grue's
     * chip, on an Ultimate 64), 2026-12-03: fitted to the frame-exact filter test, the
     * loud resonance test and Hard Track and Gloria recorded on that chip,
     * all together. No waveform DAC saturation, the cutoff DAC span x1.75,
     * a higher FilterRange with the snake compensating (the resonance grows
     * with the level as on the chip). Filter test 5.50 -> 2.30 dB; whole
     * songs on nine real 6581R4 recordings of other chips 5.77 -> 4.23 dB
     * (reSIDfp default -> this) */
    /* The same chip with its cutoff map (snake, curve knots) refitted on 7 Dec
     * 2026 to the cutoff at resonance 0 and the resonance-15 sweeps of a warm test
     * v10 recording. 8 Dec 2026: refitted again with the mixer spread (mixed
     * filter modes, test program 18), voice range and summer spread (drive),
     * map and drive together; approved by ear. Warm tunes (18) 2.839 -> 2.721
     * against the first fit (Dune 2.60 -> 2.12, Narzod 3.04 -> 2.50,
     * BMX 2.53 -> 2.06; Wizball the same, Gloria scores a little worse but
     * sounds closer). 9 Dec 2026: polished against period doubling (the model
     * dropped Wizball's lead an octave, a real 6581 doesn't): a penalty for a
     * half-frequency undertone in the mixed filter-mode test (program 17),
     * which the real chip never shows; snake, drive and knots moved a little.
     * Warm tunes 2.721 -> 2.691, better on 11 of 18; Wizball's undertone
     * bursts weaker (11-13 s -20 -> -35 dB re the lead, real -40..-44; 5 s
     * -26 -> -30, real -60); approved by ear.
     * 10 Dec 2026: refitted with SID TEST V12's music-like part. The real
     * chip turned out to period-double itself there (three lead notes drop
     * an octave for 0.2-0.4 s: pulse width 81 %, cutoff near FC 320-360),
     * while it stays clean in Wizball. The fit now matches the chip's own
     * undertone per lead note and keeps Wizball clean: lead notes real /
     * before / now -13 / -44 / -28, -26 / -40 / -26, -17 / -33 / -16 dB;
     * Wizball 5 s -36/-30 -> -60/-53 (real -60), 11.5 s -34 -> -46 (real
     * -44). Warm tunes 2.691 -> 2.726 (BMX 1.95 -> 2.47, Alien 5.30 ->
     * 5.04); approved by ear.
     * 11 Dec 2026: refitted with the least-squares fitter (all settings at
     * once, octave-drop checks in its model): test error 0.169 -> 0.134;
     * lead notes real / before / now -13 / -28 / -14, -26 / -26 / -23,
     * -17 / -16 / -17 dB; Wizball unchanged, no octave drops the chip does
     * not have. Warm tunes 2.726 -> 2.691, better on 12 of 18 (Wizball
     * 3.44 -> 3.12, BMX 2.47 -> 2.26).
     * 13 Dec 2026: more voice DC. Replaying Harsfalvi's DC measurements
     * (C= Hacking #20) showed this chip puts ~1.8x the DC per voice into
     * the filter that the profile did; the model was ~1-2 dB too bright at
     * 3-6 kHz in loud passages (Jump Jet, Frankie). VoiceDC 300 (user's pick
     * by ear on Jump Jet), everything else refitted with the least-squares
     * fitter: test error 0.134 -> 0.129, lead notes and Wizball still clean
     * (octave rows 0). Tunes 2.771 -> 2.581, better on 18 of 20 (Game Over
     * 2.49 -> 1.48, Digi Skate 2.89 -> 2.35, Frankie 3.99 -> 3.32; BMX
     * 2.26 -> 2.31, F1 2.73 -> 2.78); approved by ear. */
    { "6581R4AR 3488 grue",
      "SidResid6581SwitchDC=-1923;SidResid6581FilterCurve=0;SidResid6581FilterRange=719;"
      "SidResid6581DacRatio=2120;SidResid6581DacSlope=1733;"
      "SidResid6581VthOffset=1;SidResid6581Snake=946;SidResid6581OpampLoad=300;"
      "SidResid6581OpampGain=962;"
      "SidResid6581ResonanceQ=865;SidResid6581WaveOffset=1513;"
      "SidResid6581VoiceRange=1747;SidResid6581SummerSpread=1711;"
      "SidResid6581SummerShift=2;SidResid6581MixerSpread=1041;"
      "SidResid6581VoiceDC=300;"
      "SidResid6581CurveK0=121;SidResid6581CurveK1=-68;"
      "SidResid6581CurveK2=-220;SidResid6581CurveK3=-440;"
      "SidResid6581CurveK4=-608;SidResid6581CurveK5=-771;"
      "SidResid6581CurveK6=-831;SidResid6581CurveK7=-169;"
      "SidResid6581CurveK8=-270;SidResid6581DacSaturation=0" },
    /* The user's own MOS 6581R4AR 3488, long dead: the user recorded it in
     * 2008 and Antti Lankila analysed the recording into a cutoff curve
     * (reSID-fp fc-curves grue/6581r4ar.txt). Fitted to that curve, VICE
     * measured the same way (noise through LP and HP, where they cross). Only the cutoff was measured, so everything else is
     * chip 13's (a 6581R4AR of the same week); FilterRange, Vth offset, DAC
     * slope and the upper curve knots fitted: curve 1.54 -> 0.19 octaves
     * RMS (chip 13 -> this). A dark chip; tops out near 15 kHz (the chip
     * ~19 kHz). Real R4 recordings, not used in the fit, mostly closer than
     * with chip 13: Anal'ogue (maybe this very chip) 3.80 -> 3.14.
     * 10 Dec 2026: refitted so that Wizball #4's lead no longer drops an
     * octave (bursts of -17..-25 dB re the lead; now -46 or lower, like
     * every chip recorded in Wizball). Filter range, snake and the curve
     * knots fitted to Antti's curve and the Wizball undertone together. The
     * price is a higher cutoff floor: about 365 Hz at FC 0-512 where the
     * chip measured 215-270 Hz (curve 0.19 -> 0.35 octaves RMS, all of it
     * below FC 768). No Wizball recording of this chip exists; approved by
     * ear. */
    { "6581R4AR 3488 grue (dead)",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=437;SidResid6581DacRatio=2120;"
      "SidResid6581DacSlope=1825;SidResid6581VthOffset=121;SidResid6581Snake=1406;"
      "SidResid6581OpampLoad=300;SidResid6581ResonanceQ=857;SidResid6581WaveOffset=1520;"
      "SidResid6581VoiceRange=1608;SidResid6581SummerSpread=1209;SidResid6581CurveK0=375;"
      "SidResid6581CurveK1=-1;SidResid6581CurveK2=-677;SidResid6581CurveK3=-672;"
      "SidResid6581CurveK4=-728;SidResid6581CurveK5=-975;SidResid6581CurveK6=-905;"
      "SidResid6581CurveK7=-406;SidResid6581CurveK8=393;SidResid6581DacSaturation=0" },
    /* A real MOS 6581R4AR 5286 14; HONG KONG HH482121 HC-30 (chip 24 of the
     * fork's test recordings), recorded by Trurl in a PAL C128 (board REV 9)
     * with SID TEST V11, 8 Dec 2026. Started from "6581R4AR 3488 grue"
     * (the same type); the cutoff map (snake, curve knots), the drive (voice
     * range, summer spread) and the mixer spread fitted to the recording: fit
     * error 0.30 -> 0.136. That fit dropped Wizball #4's lead an octave in
     * two bursts (undertone -22 dB re the lead, real 6581s -40..-44), which
     * the test never showed; polished on 10 Dec 2026 with a penalty for that
     * undertone in Wizball against four real chips: -46/-43 dB, test fit
     * 0.136 -> 0.139. No tune recordings of this chip. */
    /* 11 Dec 2026: refitted with the least-squares fitter to the test v12
     * recording (all settings at once): test error 0.141 -> 0.132, Wizball clean. No tune recordings. */
    /* 18 Dec 2026: refitted with the least-squares fitter (--hinge) to Trurl's SID TEST V13 retake
     * (same C128 REV 9 and setup): test error 0.369 -> 0.136. The chip reads brighter than on 8 Dec
     * (LP/HP crossing at FC 1024 6.8 kHz, was 5.8). The V13 lead test: the old profile dropped three
     * notes an octave the real chip doesn't (-11/-17/-10 dB); the refit matches the chip's own
     * undertone on the top note (-16, real -15 dB). Wizball burst -37.8 dB. No tune recordings. */
    { "6581R4AR 5286 Trurl",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=684;"
      "SidResid6581DacRatio=2120;SidResid6581Snake=936;"
      "SidResid6581OpampGain=903;SidResid6581ResonanceQ=884;"
      "SidResid6581WaveOffset=1149;SidResid6581VoiceRange=1997;"
      "SidResid6581SummerSpread=1598;SidResid6581SummerShift=6;"
      "SidResid6581MixerSpread=1002;SidResid6581CurveK0=509;"
      "SidResid6581CurveK1=224;SidResid6581CurveK2=177;SidResid6581CurveK3=23;"
      "SidResid6581CurveK4=-88;SidResid6581CurveK5=-84;"
      "SidResid6581CurveK6=426;SidResid6581CurveK7=224;"
      "SidResid6581CurveK8=95;SidResid6581DacSlope=1519;"
      "SidResid6581VthOffset=1;SidResid6581OpampLoad=300;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581R4AR 4486 14 105; HONG KONG HH422105 HC-30 (chip 25 of
     * the fork's test recordings), recorded by Trurl in a PAL C128 (board
     * REV 7) with SID TEST V11, 9 Dec 2026. Started from "6581R4AR 3488 grue"
     * (the same type); the cutoff map (snake, curve knots), the drive
     * (summer spread) and the mixer spread fitted to the recording, the rest
     * kept: fit error 0.50 -> 0.26 (the other chips' fits reach 0.10-0.14; the
     * drive and bandpass rows stay furthest off). The highest cutoff floor of
     * the R4ARs measured (FC 256 ~770 Hz, chip 13 ~400 Hz), then a slow rise.
     * No tune recordings of this chip; Wizball #4 shows no period doubling. */
    /* 11 Dec 2026: refitted with the least-squares fitter to the test v12
     * recording (all settings at once): test error 0.264 -> 0.222, Wizball clean. No tune recordings. */
    { "6581R4AR 4486 Trurl",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=789;"
      "SidResid6581DacRatio=2120;SidResid6581Snake=1660;"
      "SidResid6581OpampGain=1041;SidResid6581ResonanceQ=1440;"
      "SidResid6581WaveOffset=469;SidResid6581VoiceRange=1306;"
      "SidResid6581SummerSpread=1881;SidResid6581SummerShift=0;"
      "SidResid6581MixerSpread=1990;SidResid6581CurveK0=461;"
      "SidResid6581CurveK1=406;SidResid6581CurveK2=63;"
      "SidResid6581CurveK3=-182;SidResid6581CurveK4=-536;"
      "SidResid6581CurveK5=-813;SidResid6581CurveK6=-959;"
      "SidResid6581CurveK7=-1000;SidResid6581CurveK8=557;"
      "SidResid6581DacSlope=1712;SidResid6581VthOffset=1;"
      "SidResid6581OpampLoad=300;SidResid6581DacSaturation=0" },
    /* A real CSG 6581R4AR 3789 14 119; HONG KONG HH342116 HC-30 (chip 26 of
     * the fork's test recordings), recorded by Trurl on a C64 (board 250425)
     * with a DualSID board, SID TEST V12, 10 Dec 2026. The darkest working
     * R4AR measured (LP/HP crossing at FC 1024 ~2.1 kHz, chip 13 ~3.4 kHz).
     * Started from "6581R4AR 3488 grue" as it was in gsync-21; cutoff map,
     * voice range, summer spread and mixer spread fitted to the recording
     * (fit error 0.27 -> 0.10). That fit dropped lead notes an octave where
     * the chip does not (V12's music-like part: -16 / -20 / -14 dB re the
     * note, the chip -37 / -47 / -46), so it was polished against the
     * chip's own undertone per lead note and Wizball #4's: now -42 dB or
     * lower in the lead part, Wizball -41 or lower; fit error 0.10 -> 0.12
     * on the test (cutoff curve 0.12 -> 0.16). 11 Dec: the knots sat at
     * their limits (K5/K6 -1000), so the cutoff map was refitted with the
     * DAC slope free (1750 -> 1465): fit error 0.162 -> 0.148, every knot
     * off its limit, undertone checks still clean (Wizball -37 dB or
     * lower). Then the resonance settings freed as well (op-amp gain,
     * resonance Q, wave offset, summer shift): 0.148 -> 0.136, the lead
     * notes -44 dB or lower, Wizball -37; the summer spread just off its
     * limit (1995), knot K7 now at +1000. Then refitted from the released
     * settings with the least-squares fitter (all settings at once, 35 min):
     * 0.136 -> 0.123, every knot but K6 off its limit, K7 back to +92, lead
     * notes -44 dB or lower, Wizball -38; the summer spread at its limit
     * (2000). No tune recordings of this chip. */
    { "6581R4AR 3789 Trurl",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=670;"
      "SidResid6581DacRatio=2120;SidResid6581DacSlope=1743;"
      "SidResid6581VthOffset=1;SidResid6581Snake=843;"
      "SidResid6581OpampLoad=300;SidResid6581OpampGain=893;"
      "SidResid6581ResonanceQ=902;SidResid6581WaveOffset=1535;"
      "SidResid6581VoiceRange=1682;SidResid6581SummerSpread=2000;"
      "SidResid6581SummerShift=46;SidResid6581MixerSpread=1027;"
      "SidResid6581CurveK0=339;SidResid6581CurveK1=-93;"
      "SidResid6581CurveK2=-298;SidResid6581CurveK3=-534;"
      "SidResid6581CurveK4=-729;SidResid6581CurveK5=-946;"
      "SidResid6581CurveK6=-1000;SidResid6581CurveK7=92;"
      "SidResid6581CurveK8=-47;SidResid6581DacSaturation=0" },
    /* A real MOS 6581 CBM 4383, KOREA AH414554 (chip 28 of the fork's test
     * recordings) IN AN SX-64 WITH ITS ORIGINAL 2200 pF FILTER CAPS (the C64
     * has 470 pF; a known SX-64 fault for the 6581), recorded by Trurl with
     * SID TEST V13, 16 Dec 2026: the chip and the SX-64 board together, so
     * the profile sets SidResid6581OldCaps. Measured: the lowpass floor at
     * FC 0-256 is ~-27 dB re the unfiltered voice (470 pF chips ~-18), as
     * 470 pF profiles rendered with the 2200 pF caps. Started from "6581 1283
     * grue" with OldCaps=1 held; everything else fitted with the
     * least-squares fitter: test error 1.04 -> 0.30 (23 min); lead notes of
     * the music-like part -37 dB or lower (the chip -46 or lower), Wizball
     * -35 (no octave drop; its references are 470 pF chips). Knot K7 at its
     * limit (-1000). No tune recordings of this chip. */
    { "6581 4383 Trurl SX-64",
      "SidResid6581OldCaps=1;SidResid6581FilterCurve=0;"
      "SidResid6581FilterRange=582;SidResid6581DacRatio=2288;"
      "SidResid6581DacSlope=1977;SidResid6581VthOffset=-95;"
      "SidResid6581Snake=1546;SidResid6581OpampGain=884;"
      "SidResid6581ResonanceQ=1047;SidResid6581WaveOffset=1196;"
      "SidResid6581VoiceRange=1630;SidResid6581SummerSpread=1634;"
      "SidResid6581SummerShift=14;SidResid6581MixerSpread=774;"
      "SidResid6581CurveK0=316;SidResid6581CurveK1=332;"
      "SidResid6581CurveK2=120;SidResid6581CurveK3=-245;"
      "SidResid6581CurveK4=-407;SidResid6581CurveK5=-648;"
      "SidResid6581CurveK6=-925;SidResid6581CurveK7=-1000;"
      "SidResid6581CurveK8=200;SidResid6581DacSaturation=0" },
    /* The same chip 28 (MOS 6581 CBM 4383, KOREA AH414554) moved by Trurl
     * into a C64 (board 250407 rev C) with the normal 470 pF filter caps
     * and recorded with SID TEST V13 again, 17 Dec 2026: the chip sounds
     * very different there (cutoff 5-7 times higher than in the SX-64).
     * Started from "6581 4383 Trurl SX-64" with the 470 pF caps (test
     * error 0.220 already), then fitted with the least-squares fitter,
     * octave-drop terms in its model: 0.220 -> 0.087; lead notes of the
     * music-like part as the chip (worst -50.5 dB, chip -50.2), Wizball
     * clean. No tune recordings of this chip. */
    { "6581 4383 Trurl",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=721;"
      "SidResid6581DacRatio=2288;SidResid6581DacSlope=1288;"
      "SidResid6581VthOffset=-95;SidResid6581Snake=1136;SidResid6581OpampGain=876;"
      "SidResid6581ResonanceQ=1136;SidResid6581WaveOffset=1276;"
      "SidResid6581VoiceRange=1399;SidResid6581SummerSpread=1340;"
      "SidResid6581SummerShift=20;SidResid6581MixerSpread=453;"
      "SidResid6581CurveK0=752;SidResid6581CurveK1=685;SidResid6581CurveK2=580;"
      "SidResid6581CurveK3=462;SidResid6581CurveK4=416;SidResid6581CurveK5=356;"
      "SidResid6581CurveK6=372;SidResid6581CurveK7=372;SidResid6581CurveK8=1000;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581R3 4885, PHILIPPINES BH467850 HC-30 (chip 29 of the fork's
     * test recordings), recorded by Trurl in a C128D (the usual 470 pF caps)
     * with SID TEST V13, 17 Dec 2026. The brightest chip measured: the
     * lowpass is already open at low FC (LP/HP crossing ~1.2 kHz at FC 0,
     * 4.4 kHz at FC 256). Started from "6581R3 0686 grue" (chip 12, the
     * nearest bright R3), fitted with the least-squares fitter, octave-drop
     * terms in its model: test error 0.245 -> 0.064; lead notes of the
     * music-like part as the chip (worst -50.6 dB, chip -49.4), Wizball
     * clean. No tune recordings of this chip. */
    { "6581R3 4885 Trurl",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=754;"
      "SidResid6581DacRatio=2238;SidResid6581DacSlope=1423;"
      "SidResid6581VthOffset=-390;SidResid6581Snake=1190;SidResid6581OpampGain=932;"
      "SidResid6581ResonanceQ=1041;SidResid6581WaveOffset=886;"
      "SidResid6581VoiceRange=1402;SidResid6581SummerSpread=1280;"
      "SidResid6581SummerShift=-1;SidResid6581MixerSpread=606;"
      "SidResid6581CurveK0=244;SidResid6581CurveK1=68;SidResid6581CurveK2=-101;"
      "SidResid6581CurveK3=-273;SidResid6581CurveK4=-354;SidResid6581CurveK5=-422;"
      "SidResid6581CurveK6=-578;SidResid6581CurveK7=-748;SidResid6581CurveK8=-215;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581 CBM 3384, TAIWAN GH315557 (chip 30 of the fork's test
     * recordings), recorded by Trurl in a C64 (board 250407) with SID TEST
     * V13, 17 Dec 2026. Its serial sits between chips 7 and 8 (the oscillating
     * and the latching 3384), but this one works normally. No revision
     * letter: R3 die by measurement. An unusual curve: dark at the bottom
     * (LP/HP crossing ~400 Hz at FC 0), then a steep rise (2.4 kHz at FC 512,
     * 11.9 kHz at FC 1024). Started from "6581 3384 grue" (chip 9, the same
     * date code), fitted with the least-squares fitter, octave-drop terms in
     * its model: test error 0.457 -> 0.079; lead notes of the music-like part
     * as the chip (worst -51.0 dB, chip -48.5), Wizball clean. No tune
     * recordings of this chip. */
    { "6581 3384 Trurl",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=706;"
      "SidResid6581DacRatio=2188;SidResid6581DacSlope=1730;"
      "SidResid6581VthOffset=15;SidResid6581Snake=832;SidResid6581OpampGain=799;"
      "SidResid6581ResonanceQ=1061;SidResid6581WaveOffset=781;"
      "SidResid6581VoiceRange=1759;SidResid6581SummerSpread=1722;"
      "SidResid6581SummerShift=-70;SidResid6581MixerSpread=1286;"
      "SidResid6581CurveK0=922;SidResid6581CurveK1=698;SidResid6581CurveK2=457;"
      "SidResid6581CurveK3=214;SidResid6581CurveK4=24;SidResid6581CurveK5=-168;"
      "SidResid6581CurveK6=-183;SidResid6581CurveK7=877;SidResid6581CurveK8=-1000;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581 3084, TAIWAN GH293109 (chip 31 of the fork's test
     * recordings), recorded by Trurl in a C64 (board 250407, the C64 of chip
     * 30) with SID TEST V13, 17 Dec 2026. No revision letter: R3 die by
     * measurement. A dark chip, almost the cutoff curve of chip 26 (Trurl's
     * 6581R4AR 3789): LP/HP crossing ~300 Hz up to FC 384, 2.1 kHz at FC 1024.
     * Started from "6581R4AR 3789 Trurl", fitted with the least-squares
     * fitter, octave-drop terms in its model: test error 0.170 -> 0.134;
     * Wizball clean (the start profile had a false burst). The chip drops
     * an octave on two lead notes of the music-like part (-36.5 and -42 dB);
     * the profile does not (worst -44.6 dB, on another note). No tune
     * recordings of this chip. */
    { "6581 3084 Trurl",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=638;"
      "SidResid6581DacRatio=2120;SidResid6581DacSlope=1689;SidResid6581VthOffset=1;"
      "SidResid6581Snake=846;SidResid6581OpampLoad=300;SidResid6581OpampGain=894;"
      "SidResid6581ResonanceQ=882;SidResid6581WaveOffset=1608;"
      "SidResid6581VoiceRange=1676;SidResid6581SummerSpread=2000;"
      "SidResid6581SummerShift=24;SidResid6581MixerSpread=715;"
      "SidResid6581CurveK0=245;SidResid6581CurveK1=-71;SidResid6581CurveK2=-254;"
      "SidResid6581CurveK3=-489;SidResid6581CurveK4=-672;SidResid6581CurveK5=-900;"
      "SidResid6581CurveK6=-1000;SidResid6581CurveK7=-1000;"
      "SidResid6581CurveK8=-216;SidResid6581DacSaturation=0" },
    /* A real MOS 6581R3 4785, PHILIPPINES IH463851 HC-30 (chip 32 of the
     * fork's test recordings), recorded by Trurl in a C64 (board 250407, the C64
     * of chips 30 and 31) with SID TEST V13, 17 Dec 2026. Dark at the bottom:
     * LP/HP crossing ~250-470 Hz up to FC 512, 3.7 kHz at FC 1024; the nearest
     * measured chip is chip 21 (Rixa's 6581R3 4885). Started from "6581R3 4885
     * Rixa", fitted with the least-squares fitter: test error 0.206 -> 0.158;
     * lead-note error 0.68 -> 0.50 dB, Wizball clean. The chip dips on one lead
     * note (-36 dB); the profile does not. No tune recordings of this chip. */
    { "6581R3 4785 Trurl",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=604;"
      "SidResid6581DacRatio=2213;SidResid6581DacSlope=1942;"
      "SidResid6581VthOffset=120;SidResid6581Snake=887;SidResid6581OpampGain=825;"
      "SidResid6581ResonanceQ=1153;SidResid6581WaveOffset=1792;"
      "SidResid6581VoiceRange=1543;SidResid6581SummerSpread=2000;"
      "SidResid6581SummerShift=113;SidResid6581MixerSpread=556;"
      "SidResid6581CurveK0=545;SidResid6581CurveK1=374;SidResid6581CurveK2=152;"
      "SidResid6581CurveK3=-78;SidResid6581CurveK4=-297;SidResid6581CurveK5=-472;"
      "SidResid6581CurveK6=-570;SidResid6581CurveK7=566;SidResid6581CurveK8=-932;"
      "SidResid6581DacSaturation=0" },
    /* A real MOS 6581R3 0486 S, PHILIPPINES BH025114 HC-30 (chip 33 of the
     * fork's test recordings): Trurl's first SID, now on a C64 board (250407)
     * that is not its original; SID TEST V13, 17 Dec 2026. Almost exactly chip
     * 2's curve (6581R3 4885): LP/HP crossing 0.8 kHz at FC 512, 9.2 kHz at
     * FC 1024. Antti Lankila measured a Trurl 6581R3 0486S in 2008 (Trurl_Ext);
     * this chip is within 0.3 octave of that curve. Started from "6581R3 4885
     * grue", fitted with the least-squares fitter: test error 0.280 -> 0.237;
     * Wizball clean. The chip drops an octave on two lead notes of the
     * music-like part (-26 and -10 dB); the profile does not reproduce that. */
    { "6581R3 0486S Trurl",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=705;"
      "SidResid6581DacRatio=2226;SidResid6581DacSlope=1772;"
      "SidResid6581VthOffset=20;SidResid6581Snake=974;SidResid6581OpampGain=892;"
      "SidResid6581ResonanceQ=955;SidResid6581WaveOffset=1374;"
      "SidResid6581VoiceRange=1477;SidResid6581SummerSpread=1437;"
      "SidResid6581SummerShift=2;SidResid6581MixerSpread=363;"
      "SidResid6581CurveK0=302;SidResid6581CurveK1=293;SidResid6581CurveK2=149;"
      "SidResid6581CurveK3=-61;SidResid6581CurveK4=-172;SidResid6581CurveK5=-229;"
      "SidResid6581CurveK6=226;SidResid6581CurveK7=-373;SidResid6581CurveK8=-1000;"
      "SidResid6581DacSaturation=0" },
    /* picosid: these three come after the 22-chip average in residfp-grue; here they are
     * appended (the board's profile numbers 36-38: numbers are never reused or moved,
     * docs/config-protocol.md). */
    /* GROUP AVERAGE DARK (19 Dec 2026):
     * the 3 dark 6581s of the average above (cutoff below 2 kHz at FC 1024, the
     * grouping of the sidtest VSID page): chips 10, 18, 31.
     * Settings: the median of these chips' profiles; the cutoff map fitted to their
     * average cutoff curve (as the 22-chip average), error 0.026 octaves.
     * Three settings moved off the medians (VoiceRange, OpampGain, WaveOffset;
     * cutoff map refitted after) because the plain medians gave Wizball #4 a
     * false undertone (-35.4 dB; the three chips' own profiles -38.7..-41.2).
     * Undertones: lead notes -46.1 dB, Wizball #4 -37.5 dB. */
    { "6581 dark average (3 chips)",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=713;"
      "SidResid6581DacRatio=2120;SidResid6581Snake=665;"
      "SidResid6581OpampGain=842;SidResid6581ResonanceQ=1148;"
      "SidResid6581WaveOffset=1600;SidResid6581VoiceRange=1616;"
      "SidResid6581SummerSpread=1729;SidResid6581SummerShift=-1;"
      "SidResid6581MixerSpread=1000;SidResid6581CurveK0=327;"
      "SidResid6581CurveK1=15;SidResid6581CurveK2=-211;"
      "SidResid6581CurveK3=-44;SidResid6581CurveK4=-348;"
      "SidResid6581CurveK5=-624;SidResid6581CurveK6=-718;"
      "SidResid6581CurveK7=-696;SidResid6581CurveK8=788;"
      "SidResid6581DacSlope=1895;SidResid6581VthOffset=200;"
      "SidResid6581DacSaturation=0" },
    /* GROUP AVERAGE MEDIUM (19 Dec 2026):
     * the 13 medium 6581s of the average above (2-12 kHz at FC 1024, the grouping
     * of the sidtest VSID page): chips 2, 4, 9, 11, 13, 19, 21, 24, 25, 26, 30,
     * 32, 33.
     * Settings: the median of these chips' profiles; the cutoff map fitted to their
     * average cutoff curve (as the 22-chip average), error 0.040 octaves.
     * Undertones: lead notes -49.2 dB, Wizball #4 -39.7 dB. */
    { "6581 medium average (13 chips)",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=630;"
      "SidResid6581DacRatio=2213;SidResid6581Snake=935;"
      "SidResid6581OpampGain=892;SidResid6581ResonanceQ=978;"
      "SidResid6581WaveOffset=1535;SidResid6581VoiceRange=1682;"
      "SidResid6581SummerSpread=1862;SidResid6581SummerShift=7;"
      "SidResid6581MixerSpread=1000;SidResid6581CurveK0=219;"
      "SidResid6581CurveK1=265;SidResid6581CurveK2=108;"
      "SidResid6581CurveK3=-149;SidResid6581CurveK4=-309;"
      "SidResid6581CurveK5=-378;SidResid6581CurveK6=-423;"
      "SidResid6581CurveK7=224;SidResid6581CurveK8=-696;"
      "SidResid6581DacSlope=1713;SidResid6581VthOffset=15;"
      "SidResid6581DacSaturation=0" },
    /* GROUP AVERAGE LIGHT (19 Dec 2026):
     * the 6 light 6581s of the average above (12 kHz or more at FC 1024, the
     * grouping of the sidtest VSID page): chips 3, 5, 6, 12, 28, 29.
     * Settings: the median of these chips' profiles; the cutoff map fitted to their
     * average cutoff curve (as the 22-chip average), error 0.053 octaves.
     * Undertones: lead notes -50.4 dB, Wizball #4 -40.1 dB. */
    { "6581 light average (6 chips)",
      "SidResid6581FilterCurve=0;SidResid6581FilterRange=676;"
      "SidResid6581DacRatio=2238;SidResid6581Snake=1167;"
      "SidResid6581OpampGain=912;SidResid6581ResonanceQ=1050;"
      "SidResid6581WaveOffset=1176;SidResid6581VoiceRange=1403;"
      "SidResid6581SummerSpread=1388;SidResid6581SummerShift=3;"
      "SidResid6581MixerSpread=850;SidResid6581CurveK0=428;"
      "SidResid6581CurveK1=238;SidResid6581CurveK2=10;"
      "SidResid6581CurveK3=-206;SidResid6581CurveK4=-390;"
      "SidResid6581CurveK5=-420;SidResid6581CurveK6=-534;"
      "SidResid6581CurveK7=-84;SidResid6581CurveK8=996;"
      "SidResid6581DacSlope=1700;SidResid6581VthOffset=-210;"
      "SidResid6581DacSaturation=0" },
