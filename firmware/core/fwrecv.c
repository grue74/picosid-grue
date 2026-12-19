/*
 * picosid-grue: the firmware update's frame collector (core/fwupdate.h). Core 0 calls it for
 * every write to $D41D-$D41F in update mode, so it's small and runs from RAM.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include "fwupdate.h"

int fw_rx_write(fw_rx *rx, int reg, uint8_t value)
{
    if (rx->state == FW_RX_OFF)
        return 0;
    if (rx->state == FW_RX_FULL)
    {
        // the worker has the last frame: the C64 didn't wait for its answer
        if (reg == 0x1e)
            rx->dropped++;
        return 0;
    }
    if (reg == 0x1e)
    {
        // a new frame (any half-collected one is given up)
        if (rx->state == FW_RX_FILLING && rx->pos)
            rx->dropped++;
        rx->kind = value;
        rx->pos = 0;
        rx->need = FW_FRAME_HEAD;
        rx->state = FW_RX_FILLING;
        return 0;
    }
    if (reg != 0x1d || rx->state != FW_RX_FILLING)
        return 0;
    rx->buf[rx->pos++] = value;
    if (rx->pos == FW_FRAME_HEAD)
    {
        const uint32_t length = rx->buf[2] | (uint32_t)rx->buf[3] << 8;
        if (length > FW_BLOCK_MAX)
        {
            rx->dropped++;
            rx->state = FW_RX_IDLE;
            return 0;
        }
        rx->need = (uint16_t)(FW_FRAME_HEAD + length + 2);
    }
    if (rx->pos < rx->need)
        return 0;
    rx->frames++;
    __sync_synchronize();           // the bytes before the state (the other core reads them)
    rx->state = FW_RX_FULL;
    return 1;
}

void fw_rx_release(fw_rx *rx)
{
    rx->pos = 0;
    __sync_synchronize();
    rx->state = FW_RX_IDLE;
}
