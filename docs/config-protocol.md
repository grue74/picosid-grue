# picosid-grue: the configuration protocol (draft 1, 2026-12-18)

The firmware is configured from the C64 by writes to SID registers that a real SID doesn't
use. This document is the contract for the config tools (a C64 .prg, a 1541 Ultimate / U64
menu: a separate project). The firmware implements it in `firmware/core/sidconfig.{h,c}`.

## Registers

| Address | Offset | Role |
|---------|--------|------|
| $D41D | 29 | value |
| $D41E | 30 | command |
| $D41F | 31 | key |

A real SID ignores writes to all three, so a tune writing there by accident hears no
difference: every write also goes on to the SID emulation as usual.

## Sending a command

1. Write the key to $D41F, four bytes in this order: `$67 $72 $75 $65` ("grue" in ASCII).
2. Write the command to $D41E.
3. Write the value to $D41D. The command runs now.

After step 3 the protocol is locked again: every command needs the key again.

- Any other write to $D41F starts the key over (a write of `$67` starts a new key).
- Writes to other SID registers in between don't matter (a tool may play sound meanwhile).
- A write to $D41D before the command, or a second write to $D41E, locks without running
  anything.
- Programs that clear the SID by writing 0 to $D400-$D41F never unlock it ($D41F gets 0).

From BASIC (profile 3):

```basic
10 FOR I=1 TO 4: READ K: POKE 54303,K: NEXT
20 POKE 54302,1: POKE 54301,3
30 DATA 103,114,117,101
```

## Commands

| Command | Value | Meaning |
|---------|-------|---------|
| $01 | 0-N | Profile: the chip profile to use (see Profiles; an unknown number is ignored). The board builds it: the sound stops for a moment (the build's time), then goes on with the new profile. The profile's chip becomes the model, and the profile that model's default (see Models). |
| $02 | $A5 | Save: store the current settings as the power-on defaults (only with value $A5). |
| $03 | 0-254, 255 | Sample loudness: the DC per volume step, in dB below a voice (0 = off ... see below); 255 = as the chip (the profile's own). |
| $04 | 0-3 | POT X mode: 0 = as a SID, 1 = calibrated, 2 = Commodore 470k preset, 3 = Atari 1M preset |
| $05 | 0-3 | POT Y mode, the same |
| $06 | 0, 1 | POT raw readout: 1 = POTX/POTY read the raw measurement (for calibration), 0 = normal |
| $08 | 0-18 | Show a setting (see Show): $D41D-$D41F read it back, as the identify answer. |
| $09 | 0, 1 | Mute: 1 fades the output out (~4 ms), 0 back in. Not saved. Any write to $D400-$D41C, or a C64 reset, also ends it (see Mute). |
| $0A | 0, 1 | Model: 0 = 6581, 1 = 8580. The board plays that model's default profile (a build, as $01). |
| $0B | 0-24 | The 6581's default profile (6581 profiles only). If the model is 6581, it plays now. |
| $0C | 25-N | The 8580's default profile (8580 profiles only). If the model is 8580, it plays now. |
| $0D | -10..+10 | Paddle range trim (a signed byte: $F6-$FF are -10..-1): about 2% of the paddle scale a step, both axes, any POT mode. Up: 255 comes sooner in the turn; down: later. Saved with $02. |
| $0E | $55 | Firmware update mode (docs/firmware-update.md): the sound stops and $D41D-$D41F carry the update's frames until the board reboots. |
| $0F | $5A | Confirm the firmware on trial (after an update; docs/firmware-update.md): it stays. The answer: `U`, $0F, a status (DONE $AA, not on trial $AE). |
| $10-$17 | 0-255 | Calibration, 16-bit raw values, low byte first: $10/$11 X min, $12/$13 X max, $14/$15 Y min, $16/$17 Y max. A value pair applies when its high byte is written. |
| $7F | $5A | Defaults: back to the firmware's defaults (not saved until $02). |


Commands not in this table are ignored.

### Show (command $08)

A tool reads the settings back with it: after the command, until the next write to any SID
register, $D41D reads 'P' ($50), $D41E the item and $D41F its value. Poll as for the
identify (up to 2 ms, until $D41D = 'P' and $D41E = the item).

| Item | Value |
|------|-------|
| 0 | the profile (the one asked for: the board may still be building it) |
| 1 | the sample loudness |
| 2, 3 | POT X / Y mode |
| 4 | the POT raw readout (0/1) |
| 5-12 | the calibration bytes, in the order of commands $10-$17 |
| 13 | how many profiles the firmware has |
| 14 | the model: 0 = 6581, 1 = 8580 |
| 15, 16 | the 6581's / the 8580's default profile |
| 17 | the first 8580 profile (the 6581s come before it) |
| 18 | the paddle range trim (a signed byte) |

A firmware older than the models doesn't answer items 14-17 (older than the trim: 18) (no 'P' and item on
$D41D/$D41E).

### Models (commands $0A-$0C)

The board keeps a default profile for each chip model and plays the current model's. That
is how SID replacements usually work (a 6581/8580 switch, a setting per model), and it lets
a SID player's autoconfig only switch the model. Profile 0 (6581 average) and 25 (8580
average) are the firmware's defaults; command $7F goes back to them, model 6581. All
three are saved with $02. Settings saved before the models load with the model and its
default from their one profile.

### Mute (command $09)

For a menu that stops the C64 (the Ultimate 64's freezer): a stopped C64 leaves the last note
sounding, and an Ultimate 64 socket's dry analog output (a jumper) comes straight from the
socket, past the U64's mixer, which is what its menu mutes. The U64 sends $09 = 1 on entering
the menu and $09 = 0 on leaving.

- The output fades to its own average level (no DC step, no click) and back; the emulation
  runs on, so envelopes go on as on a real SID.
- Any write to $D400-$D41C ends the mute (the C64 is running again), and so does /RES. So a
  tool that mutes and never unmutes (a crash, a program started from the menu) can't leave
  the board silent. The protocol's own writes ($D41D-$D41F) don't end it.
- Old firmware ignores the command.

### Sample loudness

How loud samples played through the volume register ($D418) are:

- 255: as the chip. On an 8580 profile, the profile's measured level (19-26 dB below a
  voice on the measured chips); on a 6581, no change (its samples come from the voices' DC).
- 1-60: the samples N dB below a voice (louder for smaller N).
- 0: no added sample DC (an 8580 then plays them only as loud as its own model does).

A change takes effect at once, ramped over a few milliseconds (no click).

### POT modes and calibration

**What the firmware does now** (2026-12-19, tested in a C128 with Commodore paddles): the
measurement runs from power-on, the lines without a pull. The board's input threshold is
higher than a SID's (a Commodore paddle's end took ~340 cycles where a SID reaches 255), so
the count is scaled to a SID's: as a SID and Commodore (0, 2) count 340 cycles and scale by
210/256 ($FF a little before the paddle's end); Atari (3) scales by 105/256. The range trim
($0D) moves the scale ~2% a step; the window follows the scale (the count that scales to
255, plus 30 cycles: 340 for Commodore, 651 for Atari at trim 0). A line that doesn't
charge within the window reads 255.
Calibrated (1), the raw readout ($06) and the calibration values aren't used yet: calibrated
measures as a SID. A small change is averaged over ~10 ms, a jump (a turn, the C64 switching
ports) shows at once. The list below is the design.

- **As a SID (0):** the real SID's measurement (a 256-cycle discharge, then the charge time
  counted, every 512 cycles), the count reported as is. For the 1351 mouse, extra fire
  buttons on the POT lines and Commodore paddles.
- **Calibrated (1):** a longer measurement window (1 MΩ doesn't saturate); the raw value
  scaled from the calibrated min..max to 0..255, clamped.
- **Presets (2, 3):** calibrated with fixed min/max for a Commodore 470k / an Atari 1M
  paddle.
- **Raw values** (the calibration and the raw readout) are the charge time after the
  discharge, in eighths of a SID cycle, 16 bits ($FFFF = it didn't charge within the
  window). A real SID's value is about raw / 8.
- **The calibration:** min is the value that reads 0 and max the one that reads 255.
  min > max turns the direction around. min = max is as a SID. The presets are 0..2040
  (Commodore) and 0..4340 (Atari). They are estimates until measured on the board.

Calibrating (a tool):

1. Command $06 = 1 (raw readout).
2. Ask for each paddle at both ends; read POTX/POTY (raw readout, see Reading).
3. Send $10-$17 with the measured values, then $04/$05 = 1.
4. Command $06 = 0, then $02 = $A5 to keep it.

## Profiles

The numbers are residfp-grue's 6581 profile list, in its order, then its 8580 list (from
25). The profile picks the chip: the voices, the filter, the identify answer and the
SID-model detection follow it. The defaults, and the profiles after command $7F, are 0 (6581) and 25 (8580), model 6581. The
numbers are part of this contract: new profiles are only appended, never inserted or
reordered (a new 6581 profile goes after the 8580s).

The filter column is the low-pass filter's brightness in the full model, for choosing by ear:
noise through the low-pass at four cutoff settings, the output's spectral centroid
(`firmware/tools/profileclass.py`). The 6581s range widely (dark < 400 Hz, light > 1000 Hz);
the 8580s differ little and are classed against each other (dark < 1100 Hz, light >
1280 Hz). picoconf shows the class after each name. A new profile gets its class from the
same script.

picoconf lists the profiles in its own order, not by number, and only the board's model's
(M switches the model): the averages first, then the single chips, each part from light to
dark. The same
script prints that order (its last line); it's the `order` table in `picoconf.asm`. The
numbers stay as below.

| # | profile | filter |
|---|---|---|
| 0 | 6581 average (22 chips) (the 6581 default) | mid |
| 1 | 6581 1283 grue | mid |
| 2 | 6581 2383 grue | mid |
| 3 | 6581 3284 grue | light |
| 4 | 6581 3384 grue | mid |
| 5 | 6581 3484 grue | dark |
| 6 | 6581 0784 Trurl | dark |
| 7 | 6581 1185 grue | light |
| 8 | 6581 2185 grue | mid |
| 9 | 6581 0586 Rixa | mid |
| 10 | 6581R3 4885 Rixa | dark |
| 11 | 6581R3 4885 grue | mid |
| 12 | 6581R3 0686 grue | light |
| 13 | 6581R4AR 3488 grue | dark |
| 14 | 6581R4AR 3488 grue (dead) | dark |
| 15 | 6581R4AR 5286 Trurl | mid |
| 16 | 6581R4AR 4486 Trurl | mid |
| 17 | 6581R4AR 3789 Trurl | dark |
| 18 | 6581 4383 Trurl SX-64 | dark |
| 19 | 6581 4383 Trurl | light |
| 20 | 6581R3 4885 Trurl | light |
| 21 | 6581 3384 Trurl | mid |
| 22 | 6581 3084 Trurl | dark |
| 23 | 6581R3 4785 Trurl | dark |
| 24 | 6581R3 0486S Trurl | mid |
| 25 | 8580 average (10 chips) (the 8580 default) | mid |
| 26 | 8580 model, reSIDfp sample level | mid |
| 27 | 8580R5 5092 grue | mid |
| 28 | 8580R5 3488 grue | mid |
| 29 | 8580R5 0689 Rixa | dark |
| 30 | 8580R5 1489 Trurl | mid |
| 31 | 8580R5 4587 Trurl | light |
| 32 | 8580R5 3987 Trurl | mid |
| 33 | 8580R5 4388 Trurl | mid |
| 34 | 8580R5 2187 Trurl | light |
| 35 | 8580R5 3691 Trurl | light |
| 36 | 6581 dark average (3 chips) | dark |
| 37 | 6581 medium average (13 chips) | mid |
| 38 | 6581 light average (6 chips) | light |

## Identify (on the board since 2026-12-18)

In the PD-SID's way (they write 'P','D' and read back), with our own string:

1. Write the seven bytes `$50 $49 $43 $4F $53 $49 $44` ("PICOSID", upper case: the same
   bytes in ASCII and PETSCII) to $D41D. Writes to other registers in between don't matter;
   no key is needed.
2. Read $D41D-$D41F. Until the next write to any SID register they read:

| Address | Value |
|---------|-------|
| $D41D | `$50` ('P'): a picosid |
| $D41E | the model: `$36` ('6') for a 6581, `$38` ('8') for an 8580 |
| $D41F | the protocol version: `$01` |

- **Poll:** the answer comes up to ~30 us after the last byte (the firmware learns of
  writes a little late). Read $D41D and $D41E until they are 'P' and '6'/'8', for up to
  2 ms; no answer means no picosid. On the board the first read was right in one test of
  two; with polling, always.
- A real SID (and the PD-SID) reads all three as the bus value: the last byte written,
  'D' ($44). One latched value can't be 'P' and '6' at once, so the check can't be fooled.
- The model is the active profile's (profiles 25 and up are 8580s). During a profile
  switch it is the new profile's.
- $D41D never reads 'S' ($53).

## The Ultimate 64's PD-SID detect (since 2026-12-19)

The U64 firmware (1541ultimate, `software/u64/sid_device_pdsid.cc`) detects a PD-SID at
power-on: it writes 'P' ($50) to $D41D and 'D' ($44) to $D41E, then reads $D41E. picosid
answers it, so the U64 shows "PDsid" in its socket settings:

- After 'P' on $D41D and then 'D' on $D41E, until the next write to any SID register:
  $D41E reads 'S' ($53) and $D41F reads the active profile's chip (bit 0: 0 = 6581,
  1 = 8580), as the U64's "Emulation Mode" item reads it. $D41D reads the bus value.
- Answered in core 1's write interrupt, at once: `tools/pdtest.asm` (the sequence at full
  C64 speed, 256 rounds) got it every time; with 'X' instead of 'P', never.
- The U64's "Emulation Mode" change (a write to $D41F after 'P','D') is ignored: choose a
  profile with picoconf.
- The PD-SID's own updater may now take the board for a PD-SID. It can't flash picosid over
  the bus (picosid has no such command); flash the PD-SID firmware by USB (BOOTSEL)
  instead.
- The string never matched in 200M random writes to $D41D-$D41F, nor in the dumps
  (`host/configcheck`). `tools/idtest.asm` tests it on a C64.

From BASIC:

```basic
10 FOR I=1 TO 7: READ K: POKE 54301,K: NEXT
20 IF PEEK(54301)=80 THEN PRINT "PICOSID, MODEL ";CHR$(PEEK(54302))
30 DATA 80,73,67,79,83,73,68
```

(BASIC is slow enough not to need the poll.)

## Reading (planned: needs the firmware's read support)

- POTX/POTY in raw readout mode: the raw measurement's high byte; reading the same register
  again within 8 cycles gives the low byte.

## Saved settings

Stored in the board's flash only on command $02: profile, sample loudness, POT modes and
calibration. The rest is rebuilt at power-on from the saved profile. The C64's reset
button doesn't change any setting.
