/*
 * picosid-grue's change to its residfp copy (see README.picosid.md): RESIDFP_SAMPLED.
 *
 * With RESIDFP_SAMPLED defined, the filter model's 64K-entry tables (summer, mixer, volume,
 * resonance, opamp_rev, the VCR current term) keep only every 64th entry and each
 * segment's last one: the entries picosid's fixed-point filter uses. The same code and the
 * same profile setters build them, 64 times faster and in 1/64 of the memory, so the
 * firmware can build a chip profile's filter on the board. Such a build is only for
 * exporting the tables: the residfp filter itself can't run on them (and the tables it
 * alone uses, vcr_nVg and the op-amp load table, aren't built). No threads either: the
 * builds run one after another.
 *
 * Without it (SAMPLED_SHIFT 0) every loop and size is as before.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef RESIDFP_SAMPLED_H
#define RESIDFP_SAMPLED_H

#include <cstdlib>

namespace reSIDfp
{

#ifdef RESIDFP_SAMPLED
constexpr int SAMPLED_SHIFT = 6;
#else
constexpr int SAMPLED_SHIFT = 0;
#endif

/// the entries kept of a table segment of len entries (0: none)
constexpr int sampledLen(int len)
{
    return SAMPLED_SHIFT == 0 || len == 0 ? len : (len >> SAMPLED_SHIFT) + 1;
}

/// the index in the full segment of kept entry k
constexpr int sampledIndex(int k, int len)
{
    return SAMPLED_SHIFT == 0 ? k : (k < (len >> SAMPLED_SHIFT) ? k << SAMPLED_SHIFT : len - 1);
}

/// where the full segment's entry i is kept (only every 2^SAMPLED_SHIFT th and the last)
constexpr int sampledSlot(int i, int len)
{
    return SAMPLED_SHIFT == 0 ? i : (i == len - 1 ? sampledLen(len) - 1 : i >> SAMPLED_SHIFT);
}

/// Called once per table entry a sampled build makes (~100K times per profile): the
/// firmware keeps its watchdog fed through it, pfbuild counts. Null: nothing.
#ifdef RESIDFP_SAMPLED
extern void (*sampledProgress)();
#  define RESIDFP_PROGRESS() do { if (sampledProgress != nullptr) sampledProgress(); } while (0)
#else
#  define RESIDFP_PROGRESS() do {} while (0)
#endif

/// an error residfp throws (a sampled build is for bare metal: no exceptions, it stops)
#ifdef RESIDFP_SAMPLED
#  define RESIDFP_THROW(e) std::abort()
#else
#  define RESIDFP_THROW(e) throw e
#endif

#ifdef RESIDFP_SAMPLED
/// in place of std::thread: runs the build at once
struct SequentialThread
{
    template<class F>
    explicit SequentialThread(F f) { f(); }
    void join() {}
};
#endif

} // namespace reSIDfp

#endif
