/*
 * picosid-grue: the configuration protocol. See sidconfig.h and docs/config-protocol.md.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include "sidconfig.h"

static const uint8_t key[4] = { 0x67, 0x72, 0x75, 0x65 };   /* "grue" */
static const uint8_t idString[7] = { 'P', 'I', 'C', 'O', 'S', 'I', 'D' };

#define SC_GOT_COMMAND 5

void sc_defaults(sc_settings *s)
{
    s->profile = 0;
    s->model = 0;
    s->modelProfile[0] = s->modelProfile[1] = 0;
    s->sampleLevel = SC_SAMPLE_AS_CHIP;
    s->potMode[0] = s->potMode[1] = SC_POT_AS_SID;
    s->cal[0][0] = s->cal[1][0] = 0;
    s->cal[0][1] = s->cal[1][1] = 0xffff;
    s->potTrim = 0;
}

uint8_t sc_pot_value(const sc_settings *s, int axis, uint16_t raw)
{
    uint32_t lo, hi;
    switch (s->potMode[axis & 1])
    {
    case SC_POT_CALIBRATED:
        lo = s->cal[axis & 1][0];
        hi = s->cal[axis & 1][1];
        break;
    case SC_POT_COMMODORE:
        lo = 0;
        hi = SC_POT_COMMODORE_MAX;
        break;
    case SC_POT_ATARI:
        lo = 0;
        hi = SC_POT_ATARI_MAX;
        break;
    default:
        lo = hi = 0;
        break;
    }
    if (lo == hi)
    {
        const uint32_t v = raw / SC_POT_RAW_PER_CYCLE;
        return (uint8_t)(v > 255 ? 255 : v);
    }
    const int flip = lo > hi;
    if (flip)
    {
        const uint32_t t = lo;
        lo = hi;
        hi = t;
    }
    const uint32_t r = raw < lo ? lo : raw > hi ? hi : raw;
    const uint32_t v = ((r - lo) * 255u + (hi - lo) / 2) / (hi - lo);     /* rounded */
    return (uint8_t)(flip ? 255 - v : v);
}

void sc_init(sidconfig *c, int profileCount)
{
    sc_defaults(&c->s);
    c->keyPos = 0;
    c->idPos = 0;
    c->command = 0;
    c->calLow = 0;
    c->potRaw = 0;
    c->showItem = 0;
    c->profileCount = profileCount;
    c->first8580 = profileCount;
    c->end8580 = profileCount;
    c->defaultProfile = 0;
    c->default8580 = 0;
}

static int is8580(const sidconfig *c, int profile)
{
    return profile >= c->first8580 && profile < c->end8580;
}

/* a profile of the model's chip, in range */
static int fits(const sidconfig *c, int model, int profile)
{
    return profile < c->profileCount && is8580(c, profile) == model;
}

void sc_reset(sidconfig *c)
{
    sc_defaults(&c->s);
    c->s.modelProfile[0] = c->defaultProfile;
    c->s.modelProfile[1] = c->default8580;
    c->s.model = (uint8_t)is8580(c, c->defaultProfile);
    c->s.profile = c->s.modelProfile[c->s.model];
}

void sc_settle(sidconfig *c)
{
    sc_settings *s = &c->s;
    if (s->profile >= c->profileCount)
        s->profile = c->defaultProfile;
    if (s->model == SC_MODEL_UNSET)
    {
        /* an older record: its one profile becomes its model's default */
        s->model = (uint8_t)is8580(c, s->profile);
        s->modelProfile[s->model] = s->profile;
        s->modelProfile[!s->model] = s->model ? c->defaultProfile : c->default8580;
    }
    if (s->model > 1)
        s->model = 0;
    if (s->potTrim > SC_POT_TRIM_MAX || s->potTrim < -SC_POT_TRIM_MAX)
        s->potTrim = 0;
    if (!fits(c, 0, s->modelProfile[0]))
        s->modelProfile[0] = c->defaultProfile;
    if (!fits(c, 1, s->modelProfile[1]))
        s->modelProfile[1] = c->default8580;
    if (!fits(c, s->model, s->modelProfile[s->model]))
        s->model = (uint8_t)is8580(c, s->modelProfile[0]);   /* no 8580 profiles */
    s->profile = s->modelProfile[s->model];
}

static int run(sidconfig *c, uint8_t cmd, uint8_t v)
{
    switch (cmd)
    {
    case SC_CMD_IDENTIFY:
        return SC_EV_IDENTIFY;
    case SC_CMD_PROFILE:
        /* the profile, and with it its model; it becomes that model's default */
        if (v >= c->profileCount)
            return SC_EV_NONE;
        c->s.model = (uint8_t)is8580(c, v);
        c->s.modelProfile[c->s.model] = v;
        c->s.profile = v;
        return SC_EV_PROFILE;
    case SC_CMD_MODEL:
        if (v > 1 || !fits(c, v, c->s.modelProfile[v]))
            return SC_EV_NONE;
        c->s.model = v;
        c->s.profile = c->s.modelProfile[v];
        return SC_EV_PROFILE;
    case SC_CMD_DEFAULT_6581:
    case SC_CMD_DEFAULT_8580:
    {
        /* the active profile changes too if it is that model's */
        const int m = cmd - SC_CMD_DEFAULT_6581;
        if (!fits(c, m, v))
            return SC_EV_NONE;
        c->s.modelProfile[m] = v;
        c->s.profile = c->s.modelProfile[c->s.model];
        return SC_EV_PROFILE;
    }
    case SC_CMD_SAVE:
        return v == SC_SAVE_MAGIC ? SC_EV_SAVE : SC_EV_NONE;
    case SC_CMD_MUTE:
        if (v > 1)
            return SC_EV_NONE;
        return v ? SC_EV_MUTE : SC_EV_UNMUTE;
    case SC_CMD_SHOW:
        if (v >= SC_SHOW_ITEMS)
            return SC_EV_NONE;
        c->showItem = v;
        return SC_EV_SHOW;
    case SC_CMD_SAMPLE_LEVEL:
        c->s.sampleLevel = v;
        return SC_EV_SAMPLE_LEVEL;
    case SC_CMD_POT_MODE_X:
    case SC_CMD_POT_MODE_Y:
        if (v >= SC_POT_MODES)
            return SC_EV_NONE;
        c->s.potMode[cmd - SC_CMD_POT_MODE_X] = v;
        return SC_EV_POT;
    case SC_CMD_POT_TRIM:
    {
        const int8_t t = (int8_t)v;
        if (t > SC_POT_TRIM_MAX || t < -SC_POT_TRIM_MAX)
            return SC_EV_NONE;
        c->s.potTrim = t;
        return SC_EV_POT;
    }
    case SC_CMD_POT_RAW:
        if (v > 1)
            return SC_EV_NONE;
        c->potRaw = v;
        return SC_EV_POT;
    case SC_CMD_UPDATE:
        return v == SC_UPDATE_MAGIC ? SC_EV_UPDATE : SC_EV_NONE;
    case SC_CMD_CONFIRM:
        return v == SC_CONFIRM_MAGIC ? SC_EV_CONFIRM : SC_EV_NONE;
    case SC_CMD_DEFAULTS:
        if (v != SC_DEFAULTS_MAGIC)
            return SC_EV_NONE;
        sc_reset(c);
        c->potRaw = 0;
        return SC_EV_DEFAULTS;
    default:
        if (cmd >= SC_CMD_CAL_FIRST && cmd <= SC_CMD_CAL_LAST)
        {
            const int k = cmd - SC_CMD_CAL_FIRST;      /* even: low byte, odd: high byte */
            if (!(k & 1))
            {
                c->calLow = v;
                return SC_EV_NONE;
            }
            c->s.cal[k >> 2][(k >> 1) & 1] = (uint16_t)(c->calLow | v << 8);
            return SC_EV_POT;
        }
        return SC_EV_NONE;
    }
}

uint8_t sc_show_value(const sidconfig *c, int item)
{
    switch (item)
    {
    case SC_SHOW_PROFILE: return c->s.profile;
    case SC_SHOW_SAMPLE_LEVEL: return c->s.sampleLevel;
    case SC_SHOW_POT_MODE_X: return c->s.potMode[0];
    case SC_SHOW_POT_MODE_Y: return c->s.potMode[1];
    case SC_SHOW_POT_RAW: return c->potRaw;
    case SC_SHOW_PROFILE_COUNT: return (uint8_t)c->profileCount;
    case SC_SHOW_MODEL: return c->s.model;
    case SC_SHOW_DEFAULT_6581: return c->s.modelProfile[0];
    case SC_SHOW_DEFAULT_8580: return c->s.modelProfile[1];
    case SC_SHOW_FIRST_8580: return (uint8_t)c->first8580;
    case SC_SHOW_POT_TRIM: return (uint8_t)c->s.potTrim;
    default:
        if (item >= SC_SHOW_CAL_FIRST && item <= SC_SHOW_CAL_LAST)
        {
            const int k = item - SC_SHOW_CAL_FIRST;     /* as commands $10-$17 */
            const uint16_t v = c->s.cal[k >> 2][(k >> 1) & 1];
            return (uint8_t)((k & 1) ? v >> 8 : v);
        }
        return 0;
    }
}

int sc_write(sidconfig *c, int reg, uint8_t value)
{
    switch (reg)
    {
    case SC_REG_KEY:
        if (c->keyPos < 4 && value == key[c->keyPos])
            c->keyPos++;
        else
            c->keyPos = value == key[0] ? 1 : 0;
        return SC_EV_NONE;
    case SC_REG_COMMAND:
        if (c->keyPos == 4)
        {
            c->command = value;
            c->keyPos = SC_GOT_COMMAND;
        }
        else
            c->keyPos = 0;
        return SC_EV_NONE;
    case SC_REG_VALUE:
        /* the identify string, on its own (other registers in between don't matter) */
        if (value == idString[c->idPos])
        {
            if (++c->idPos == sizeof idString)
            {
                c->idPos = 0;
                c->keyPos = 0;
                return SC_EV_PICOSID;
            }
        }
        else
            c->idPos = value == idString[0] ? 1 : 0;
        if (c->keyPos == SC_GOT_COMMAND)
        {
            c->keyPos = 0;
            return run(c, c->command, value);
        }
        c->keyPos = 0;
        return SC_EV_NONE;
    default:
        return SC_EV_NONE;
    }
}
