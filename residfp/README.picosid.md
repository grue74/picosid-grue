# residfp (picosid-grue's copy)

A copy of [residfp-grue](https://github.com/grue74/residfp-grue), taken from commit
`46c9cce879faaf56c38e33fee23df897ce84b4c0` on 2026-12-17. Only the library sources
(`src/`) and the documentation files were copied.

picosid-grue builds from this copy, not from the original: changes needed here (e.g. an
API to export the filter model's tables for the reduced filter) are made in this copy,
and the original project stays as it is.

GPL v2 or later, as the original: see `COPYING` and `AUTHORS`.

## Changes in this copy

- `RESIDFP_SAMPLED` (`src/Sampled.h`, 2026-12-18): the 64K-entry filter tables built at
  every 64th entry plus each segment's last (the fixed-point filter's entries), without
  threads, and without the tables only residfp's own filter uses. This is for building a
  chip profile on the board. Without the define, everything is as before: pfexport's
  output is byte-identical.
- `src/chip_profiles_6581.inc` (2026-12-19): residfp-grue's dark, medium and light 6581
  averages (from its commit 1cd2379) appended at the end, after the copy's own 6581s, so
  that no profile number moves (picosid's profiles 36-38).
