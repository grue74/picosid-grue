/*
 * picosid-grue: the configuration protocol (docs/config-protocol.md): writes to $D41D-$D41F
 * after a 4-byte key. Core 0 calls sc_write for every SID write to those registers; a
 * completed command comes back as an event, for the firmware to act on (core 1 switches
 * profiles, the POT code takes its modes, ...).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_SIDCONFIG_H
#define PICOSID_SIDCONFIG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SC_REG_VALUE 0x1d
#define SC_REG_COMMAND 0x1e
#define SC_REG_KEY 0x1f

enum
{
    SC_CMD_IDENTIFY = 0x00,
    SC_CMD_PROFILE = 0x01,
    SC_CMD_SAVE = 0x02,
    SC_CMD_SAMPLE_LEVEL = 0x03,
    SC_CMD_POT_MODE_X = 0x04,
    SC_CMD_POT_MODE_Y = 0x05,
    SC_CMD_POT_RAW = 0x06,
    SC_CMD_SHOW = 0x08,             /* a setting on $D41D-$D41F (SC_SHOW_*) */
    SC_CMD_MUTE = 0x09,             /* 1: fade the output out, 0: back in (not saved; any
                                       write to $D400-$D41C or a reset ends it) */
    SC_CMD_MODEL = 0x0a,            /* 0: 6581, 1: 8580: plays that model's default profile */
    SC_CMD_DEFAULT_6581 = 0x0b,     /* the 6581's default profile (a 6581 profile) */
    SC_CMD_DEFAULT_8580 = 0x0c,     /* the 8580's default profile (an 8580 profile) */
    SC_CMD_POT_TRIM = 0x0d,         /* the paddle range trim, -10..+10 (a signed byte): ~2% of
                                       the scale a step, both axes, any POT mode */
    SC_CMD_UPDATE = 0x0e,           /* SC_UPDATE_MAGIC: the firmware update mode
                                       (docs/firmware-update.md), until the board reboots */
    SC_CMD_CONFIRM = 0x0f,          /* SC_CONFIRM_MAGIC: keep the firmware on trial (after
                                       an update); the answer as update mode's */
    SC_CMD_CAL_FIRST = 0x10,        /* 0x10-0x17: X min, X max, Y min, Y max, low byte first */
    SC_CMD_CAL_LAST = 0x17,
    SC_CMD_DEFAULTS = 0x7f,
};

#define SC_SAVE_MAGIC 0xa5
#define SC_DEFAULTS_MAGIC 0x5a
#define SC_UPDATE_MAGIC 0x55
#define SC_CONFIRM_MAGIC 0x5a
#define SC_SAMPLE_AS_CHIP 255
#define SC_MODEL_UNSET 0xff         /* settings saved before the models (sc_settle fills in) */
#define SC_POT_TRIM_MAX 10

enum { SC_POT_AS_SID, SC_POT_CALIBRATED, SC_POT_COMMODORE, SC_POT_ATARI, SC_POT_MODES };
/* what command $08 shows: its value is the item */
enum
{
    SC_SHOW_PROFILE,
    SC_SHOW_SAMPLE_LEVEL,
    SC_SHOW_POT_MODE_X,
    SC_SHOW_POT_MODE_Y,
    SC_SHOW_POT_RAW,
    SC_SHOW_CAL_FIRST,              /* 5-12: the calibration bytes, as commands $10-$17 */
    SC_SHOW_CAL_LAST = SC_SHOW_CAL_FIRST + 7,
    SC_SHOW_PROFILE_COUNT,          /* 13 */
    SC_SHOW_MODEL,                  /* 14: 0 = 6581, 1 = 8580 */
    SC_SHOW_DEFAULT_6581,           /* 15 */
    SC_SHOW_DEFAULT_8580,           /* 16 */
    SC_SHOW_FIRST_8580,             /* 17: the first 8580 profile (the 6581s come first) */
    SC_SHOW_POT_TRIM,               /* 18: the paddle range trim (a signed byte) */
    SC_SHOW_ITEMS
};

/* the settings (what is saved) */
typedef struct sc_settings
{
    uint8_t profile;                /* the active one: always modelProfile[model] */
    uint8_t model;                  /* 0 = 6581, 1 = 8580; SC_MODEL_UNSET: from profile */
    uint8_t modelProfile[2];        /* each model's default profile */
    uint8_t sampleLevel;            /* SC_SAMPLE_AS_CHIP, or dB below a voice (0 = no DC) */
    uint8_t potMode[2];             /* X, Y */
    uint16_t cal[2][2];             /* [X/Y][min/max], raw */
    int8_t potTrim;                 /* the paddle range trim, -10..+10 */
} sc_settings;

/* what a completed command asks for */
enum
{
    SC_EV_NONE,
    SC_EV_PROFILE,                  /* settings.profile changed */
    SC_EV_SAVE,
    SC_EV_SAMPLE_LEVEL,
    SC_EV_POT,                      /* a POT mode, the raw readout or a calibration changed */
    SC_EV_IDENTIFY,
    SC_EV_DEFAULTS,                 /* the settings are back to the defaults */
    SC_EV_PICOSID,                  /* "PICOSID" was written to $D41D: show the answer */
    SC_EV_SHOW,                     /* command $08: show item showItem (sc_show_value) */
    SC_EV_MUTE,                     /* command $09 = 1 */
    SC_EV_UNMUTE,                   /* command $09 = 0 */
    SC_EV_UPDATE,                   /* command $0E: the update mode */
    SC_EV_CONFIRM,                  /* command $0F: confirm the firmware on trial */
};

/* the identify answer (docs/config-protocol.md), on $D41D-$D41F until the next SID write */
#define SC_ID_SIGN 0x50             /* 'P' */
#define SC_ID_6581 0x36             /* '6' */
#define SC_ID_8580 0x38             /* '8' */
#define SC_ID_VERSION 1             /* the protocol version */

typedef struct sidconfig
{
    sc_settings s;
    uint8_t keyPos;                 /* key bytes matched (0-4); 5 = got the command */
    uint8_t idPos;                  /* "PICOSID" bytes matched on $D41D (0-6) */
    uint8_t command;
    uint8_t calLow;                 /* the low byte of a calibration pair */
    uint8_t potRaw;                 /* the raw readout is on */
    uint8_t showItem;               /* the item command $08 asked for */
    int profileCount;               /* profiles the firmware has */
    int first8580;                  /* the 8580s: first8580 to end8580 - 1 (sc_init: none); */
    int end8580;                    /* 6581s appended later come after them */
    uint8_t defaultProfile;         /* the 6581 default command $7F sets (sc_init: 0) */
    uint8_t default8580;            /* and the 8580's (sc_init: first8580, if any) */
} sidconfig;

void sc_defaults(sc_settings *s);
void sc_init(sidconfig *c, int profileCount);
/* the firmware's defaults into c->s: model 6581, the default profiles */
void sc_reset(sidconfig *c);
/* settings from the log made whole: each model's profile of its own chip, in range, the
   model from the profile for older records; profile = modelProfile[model] */
void sc_settle(sidconfig *c);

/* a write to $D41D-$D41F (other registers: ignored); returns an SC_EV_ */
int sc_write(sidconfig *c, int reg, uint8_t value);
/* the value of a command $08 item (SC_SHOW_*) */
uint8_t sc_show_value(const sidconfig *c, int item);

/*
 * The POTs. A raw measurement is the charge time after the discharge in eighths of a SID
 * cycle (16 bits; 0xffff = didn't charge within the window). A real SID counts whole cycles
 * and stops at 255, so "as a SID" is raw / 8, clamped. The calibrated modes scale min..max
 * to 0..255. min > max turns the direction around; min == max is as a SID.
 */
#define SC_POT_RAW_PER_CYCLE 8
/* the presets: 0 to the charge time of a 470k / 1M paddle on the C64's 1 nF. Estimates
   from the real SID reaching 255 at about 470k; to be measured on the board */
#define SC_POT_COMMODORE_MAX (255 * SC_POT_RAW_PER_CYCLE)
#define SC_POT_ATARI_MAX (255 * SC_POT_RAW_PER_CYCLE * 1000 / 470)

/* the value POTX/POTY reads as, for axis 0/1, from a raw measurement */
uint8_t sc_pot_value(const sc_settings *s, int axis, uint16_t raw);

#ifdef __cplusplus
}
#endif

#endif
