/*
 * picosid-grue: the fixed-point 6581 filter inside the host reference renderer
 * (see fixedfilter.cpp).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_FIXEDFILTER_H
#define PICOSID_FIXEDFILTER_H

#include <cstdint>
#include <vector>

namespace reSIDfp { class SID; }
struct pf6581_params;

namespace picosid
{

/// Replace the SID's 6581 filter with the fixed-point one (after the profile and the
/// reset). check: keep the residfp filter, and compare one step at a time.
/// avg: the voices averaged over the div cycles; cic: a 2nd-order CIC instead (a triangle over
/// 2 x div cycles: sinc^2, the aliasing bands ~2x further down in dB)
bool fixedFilterInstall(reSIDfp::SID& sid, bool check, int div = 1, bool avg = false, bool cic = false);

/// The fixed filter's parameters for the SID's 6581 model and profile
bool fixedFilterExport(reSIDfp::SID& sid, pf6581_params& p, int div = 1);

/// The SID's voice DAC tables (4096 + 256), with its profile applied
void fixedFilterVoiceDACs(reSIDfp::SID& sid, float* osc, float* env);

/// Record the fixed filter's per-cycle inputs (v0, v1, v2, env0 | env1 << 8 | env2 << 16)
/// while it runs (nullptr: stop)
void fixedFilterRecordInputs(std::vector<int32_t>* to);

/// Print what check mode counted
void fixedFilterReport();

}

#endif
