/*
 * picosid-grue: the ring from core 0 (the voices) to core 1 (the filter), core 0's side.
 *
 * Entries: frames (the voices' sums for one filter step), the filter's register writes
 * ($D415-$D418), a reset, the self-test's markers.
 *
 * On the bus (lossy = true) core 0 must never wait: if it stops reading the PIO, the
 * PIO's FIFO overflows and C64 writes are lost. So when core 1 falls behind:
 * - Frames are dropped while fewer than RESERVE entries are free (sound only: a gap).
 * - Writes use the reserve. If even that runs out, they go to a shadow of $D415-$D418
 *   (dirty); frames are dropped from then on. Once there is room again, one RESYNC entry
 *   carries the shadow (and a pending reset) before the next frame. Since no frame was
 *   kept in between, collapsing those writes into their last values changes nothing.
 * The self-test (lossy = false) waits instead: every frame counts for its hash.
 *
 * Shared provides: RingEntry ring[SIZE]; volatile uint32_t head, tail; static barrier();
 * waitForSpace() (called while the ring is full and the producer may wait).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_FRAMERING_H
#define PICOSID_FRAMERING_H

#include <cstdint>

namespace picosid
{

struct RingEntry
{
    int32_t v[3];           ///< frame: the sums; RESYNC: v[0] = 1 for a reset first
    uint8_t b[3];           ///< frame: the envelopes; WRITE: reg, value; RESYNC: $15-$17
    uint8_t kind;           ///< RK_*
};

enum : uint8_t
{
    RK_FRAME,
    RK_WRITE,
    RK_RESET,
    RK_RESYNC,              ///< v[0] & 1: reset first; then $15-$17 = b[0..2], $18 = v[1]
    RK_TEST_START,
    RK_TEST_END,
};

template <uint32_t SIZE, class Shared>
struct RingProducer
{
    static constexpr uint32_t RESERVE = 64;

    Shared* sh = nullptr;
    uint32_t head = 0;
    bool lossy = false;
    bool dirty = false;             ///< writes are in the shadow, a RESYNC is due
    bool resetPending = false;
    uint8_t shadow[4] = {0, 0, 0, 0};   ///< $D415-$D418 as last written
    uint32_t dropped = 0;           ///< frames dropped
    uint32_t maxFill = 0;

    uint32_t space() const { return SIZE - (head - sh->tail); }

    void put(const RingEntry& e)
    {
        sh->ring[head % SIZE] = e;
        Shared::barrier();
        sh->head = ++head;
        const uint32_t fill = head - sh->tail;
        if (fill > maxFill)
            maxFill = fill;
    }

    void putWaiting(const RingEntry& e)
    {
        while (space() == 0)
            sh->waitForSpace();
        put(e);
    }

    /// the RESYNC entry if one is due and there is room above the reserve
    bool resync()
    {
        if (!dirty)
            return true;
        if (space() <= RESERVE)
            return false;
        RingEntry e = {};
        e.kind = RK_RESYNC;
        e.v[0] = resetPending ? 1 : 0;
        e.v[1] = shadow[3];
        e.b[0] = shadow[0];
        e.b[1] = shadow[1];
        e.b[2] = shadow[2];
        put(e);
        dirty = resetPending = false;
        return true;
    }

    void frame(const int32_t v[3], const uint8_t env[3])
    {
        RingEntry e;
        e.v[0] = v[0];
        e.v[1] = v[1];
        e.v[2] = v[2];
        e.b[0] = env[0];
        e.b[1] = env[1];
        e.b[2] = env[2];
        e.kind = RK_FRAME;
        if (!lossy)
        {
            putWaiting(e);
            return;
        }
        if (!resync() || space() <= RESERVE)
        {
            dropped++;
            return;
        }
        put(e);
    }

    void write(int reg, uint8_t value)
    {
        shadow[reg - 0x15] = value;
        RingEntry e = {};
        e.b[0] = static_cast<uint8_t>(reg);
        e.b[1] = value;
        e.kind = RK_WRITE;
        if (!lossy)
        {
            putWaiting(e);
            return;
        }
        if (dirty)
            return;                 // the RESYNC will carry it
        if (space() == 0)
        {
            dirty = true;
            return;
        }
        put(e);
    }

    void reset()
    {
        shadow[0] = shadow[1] = shadow[2] = shadow[3] = 0;    // a SID reset clears them
        RingEntry e = {};
        e.kind = RK_RESET;
        if (!lossy)
        {
            dirty = resetPending = false;   // the reset makes an older shadow moot
            putWaiting(e);
            return;
        }
        if (dirty || space() == 0)
        {
            dirty = resetPending = true;
            return;
        }
        put(e);
    }

    /// a marker (the self-test's): waits for room
    void marker(uint8_t kind)
    {
        RingEntry e = {};
        e.kind = kind;
        putWaiting(e);
    }
};

} // namespace picosid

#endif
