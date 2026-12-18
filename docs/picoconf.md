# picoconf: choosing the chip profile on the C64

`picoconf.prg` is the C64 tool for picosid's settings. It picks the **chip profile**: which
measured SID the board sounds like.

## Starting it

The picosid must be the SID at $D400: the C64's own socket, or socket 1 on an Ultimate 64.

```
LOAD"PICOCONF",8
RUN
```

From an Ultimate's file browser, run the .prg directly.

## The main screen

```
picosid configuration
Board: picosid, model 6581, profile 13

 6581 average (22 chips)           mid
 6581 1283 grue                    mid
 ...
 6581R4AR 3488 grue, default       dark
 ...

CRSR: move  RETURN: use  S: save
D: defaults  P: paddles  Q: quit
```

- **The board line** shows the model (6581 or 8580) and the active profile, read back from
  the board. "No picosid found" means the board didn't answer. It may run other firmware,
  or sit at another address. picoconf then sends its commands anyway.
- **The list** has every profile, with the active one in yellow. After each name is its
  filter class:
  - **dark:** a muffled low-pass, like many late 6581s (R4AR).
  - **mid:** in between.
  - **light:** a bright, open filter.

  The class is measured from the filter: noise through the low-pass at a few cutoff
  settings. The 6581s differ a lot. The 8580s differ little, so they're classed against
  each other. Profiles 0-24 are 6581s and 25-35 are 8580s. The name gives the chip's
  revision and date code (e.g. 3488 = week 34 of 1988) and who recorded it.

## The keys

| Key | What it does |
|---|---|
| CRSR up/down | Move in the list (it scrolls). |
| RETURN | Use the profile under the cursor. "Building the profile..." appears, and the sound stops for about a second while the board builds it. Then "Done.". Choosing an 8580 profile makes the board an 8580, and a 6581 profile makes it a 6581. |
| S | Save the current settings as the power-on default. Without it, the board goes back to its saved profile at the next power-on. |
| D | Back to the firmware's defaults (profile 13, 6581R4AR 3488). Asks Y/N first. Not saved until S. |
| P | The paddle screen. Paddles aren't supported yet: leave it with ←. |
| Q or RUN/STOP | Quit to BASIC. |

A tune can play right after picoconf quits: the profile stays until the next power-on, or
for good after S.

## Choosing a profile

- Pick a 6581 profile for 6581 tunes and an 8580 profile for 8580 tunes. Most tunes before
  1987 were written on a 6581.
- If filtered sounds are too muffled, try a **mid** or **light** profile. If they sound harsh
  or thin, try a **dark** one. Composers wrote for the chip they had, so no single profile
  is right for every tune.
- Profile 0 (the 6581 average) and 25 (the 8580 average) are safe starting points.

## Without picoconf

The same from BASIC, or from a program of your own: write the key "grue" to $D41F, then
command 1 to $D41E, then the profile number to $D41D. Profile 14 here:

```basic
10 FOR I=1 TO 4: READ K: POKE 54303,K: NEXT
20 POKE 54302,1: POKE 54301,14
30 DATA 103,114,117,101
```

To save it: the key again, then `POKE 54302,2: POKE 54301,165`. All commands:
[config-protocol.md](config-protocol.md).
