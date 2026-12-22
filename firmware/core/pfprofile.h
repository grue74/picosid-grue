/*
 * picosid-grue: a chip profile's fixed-filter parameters (6581 or 8580), built from
 * residfp's model (RESIDFP_SAMPLED: only the entries the fixed filter uses), as the
 * firmware does at power-on and on a profile switch. host/pfbuild runs the same code and
 * pfcompare.py checks it against pfexport's full builds.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_PFPROFILE_H
#define PICOSID_PFPROFILE_H

#include "pfilter6581.h"
#include "pfilter8580.h"

/// the profiles residfp has, one numbering (the configuration's profile number, a contract:
/// docs/config-protocol.md): its first 25 6581 profiles (0-24), then its 8580 profiles (25
/// on), then any 6581 profiles after its first 25. So a profile added to either list never
/// moves another's number.
int pf_profile_count(void);
const char* pf_profile_name(int index);
int pf_profile6581_count(void);
/// an 8580 profile (else a 6581's)
bool pf_profile_is8580(int index);
/// an 8580 profile's index in the 8580 list (-1: not an 8580's)
int pf_profile8580_index(int index);

/// called now and then during a build (null: nothing; see residfp's Sampled.h)
void reSIDfp_sampledProgress(void (*progress)());

/// the profile's combined waveforms (0 weak, 1 average, 2 strong: the pulldown table)
int pf_profile_combined(int index);

/**
 * Builds profile \a index into \a p (rateDiv SID cycles per filter step) and its voice DAC
 * tables. The tables are built in place in \a p: no second copy. Heap: ~45 KB while it
 * runs. False if there's no such profile or the model doesn't fit the fixed filter.
 */
bool pf_build_profile(int index, pf6581_params* p, float oscDAC[4096], float envDAC[256], int rateDiv);

/// the 8580 profiles residfp has (index: in that list, pf_profile8580_index)
int pf_profile8580_count(void);
const char* pf_profile8580_name(int index);
/// Builds 8580 profile \a index (in the 8580 list) into \a p and the 8580's voice DAC
/// tables (as pf_build_profile: the tables in place in \a p). Heap: ~6 KB while it runs.
bool pf_build_profile8580(int index, pf8580_params* p, float oscDAC[4096], float envDAC[256], int rateDiv);

#endif
