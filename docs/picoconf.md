# picoconf: picosid's settings on the C64

`picoconf.prg` is the C64 tool for picosid's settings. It picks the **chip profile** (which
measured SID the board sounds like), each chip model's **default profile**, and the
**paddle** settings.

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
Board: picosid, model 6581, profile 0
Default (+): 6581  0, 8580 25
+*  0 6581 average (22 chips)          mid
    1 6581 1283 grue                   mid
 ...
+  25 8580 average (10 chips)          mid
 ...

CRSR: move  RETURN: use  M: 6581/8580
S: save D: defaults P: paddles Q: quit
```

- **The board line** shows the model (6581 or 8580) and the active profile, read back from
  the board. "No picosid found" means the board didn't answer. It may run other firmware,
  or sit at another address. picoconf then sends its commands anyway.
- **The defaults line** shows each model's default profile. The board keeps one default
  for the 6581 and one for the 8580, and plays the current model's (as SID replacements
  usually do: a 6581/8580 switch, a setting for each). Older picosid firmware has no
  defaults: then the line isn't shown.
- **The list** has the current model's profiles only: in 6581 mode the 6581s, in 8580
  mode the 8580s (M switches). The averages come first, then the single chips, each part
  from light to dark. The number before a name is the profile's number (the one to use
  from BASIC). `*` and yellow mark the active one, `+` the model's default. (With an older
  picosid firmware that has no models, the list has every profile.) After each name is its filter class:
  - **dark:** a muffled low-pass, like many late 6581s (R4AR).
  - **mid:** in between.
  - **light:** a bright, open filter.

  The class is measured from the filter: noise through the low-pass at a few cutoff
  settings. The 6581s differ a lot. The 8580s differ little, so they're classed against
  each other. Profiles 0-24 and 36-38 are 6581s, 25-35 are 8580s. The name gives the chip's
  revision and date code (e.g. 3488 = week 34 of 1988) and who recorded it.

## The keys

| Key | What it does |
|---|---|
| CRSR up/down | Move in the list (it scrolls). |
| RETURN | Use the profile under the cursor. "Building the profile..." appears, and the sound stops for about a second while the board builds it. Then "Done: now its model's default (+).". Choosing an 8580 profile makes the board an 8580, and a 6581 profile makes it a 6581; the profile becomes that model's default. |
| M | Switch the model: from the 6581's default profile to the 8580's, or back (a build, as RETURN's). The list then shows the other model's profiles. |
| S | Save the current settings as the power-on default: the model, both defaults and the paddle settings. Without it, the board goes back to its saved settings at the next power-on. |
| D | Back to the firmware's defaults: model 6581, the defaults 0 (6581 average) and 25 (8580 average), the paddles as a SID with no trim. Asks Y/N first. Not saved until S. |
| P | The paddle screen (see Paddles). |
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

## Paddles

picosid reads paddles (and other POT devices) on $D419/$D41A as a SID does, from power-on;
no PC or tool is needed. It was tested in a C128 with Commodore paddles. (In an Ultimate 64
Elite-II the paddle lines were measured not to reach the SID socket, so picosid sees no
paddle there; whether they should is asked upstream, GideonZ/1541ultimate#1215.)

The board's input works a little differently from a SID's, so picosid scales its
measurement to a SID's range: a Commodore paddle reads 0 at one end and 255 a little
before the other end, so it surely reaches 255.

```
picosid paddles
Port 1               Port 2
 X 132  Y   0        X 255  Y 255

POT X mode: as a SID
POT Y mode: as a SID

Range trim: 0  (about 2% a step)

+, -: paddle range: up reaches 255 sooner
X, Y: the next mode for that axis
```

The values at the top are live: turn a paddle to see it. A port with nothing in it reads
255.

| Key | What it does |
|---|---|
| X, Y | The next POT mode for that axis: **as a SID** or **Commodore 470k** (Commodore paddles, the 1351 mouse), **Atari 1M** (Atari paddles: they have twice the resistance, so picosid counts twice as long and scales by half), **calibrated** (not done yet: it works as a SID). |
| + | Range trim up: 255 comes sooner in the turn. |
| - | Range trim down: 255 comes later; more of the turn for the values below it. |
| C, 2 | Calibrate port 1 / port 2 (not used by the firmware yet). |
| ← | Back to the main screen. |

The range trim goes from -10 to +10, about 2% of the scale a step, for both axes and any
mode. Set it with a paddle at its far end: turn the trim down until 255 comes only right at
the end, or up if the end doesn't reach 255. The trim and the modes take effect at once;
**S on the main screen saves them**.

The paddle screen runs with interrupts off (the C64's keyboard scan would switch the paddle
lines between the ports), so the keys are read directly: press one at a time.

## Without picoconf

The same from BASIC, or from a program of your own: write the key "grue" to $D41F, then
command 1 to $D41E, then the profile number to $D41D. Profile 14 here:

```basic
10 FOR I=1 TO 4: READ K: POKE 54303,K: NEXT
20 POKE 54302,1: POKE 54301,14
30 DATA 103,114,117,101
```

To save it: the key again, then `POKE 54302,2: POKE 54301,165`. The paddle type is
command 4 (POT X) and 5 (POT Y): 0 as a SID, 3 Atari; the range trim command 13 (-10 is
246, +10 is 10). All commands: [config-protocol.md](config-protocol.md).

On an Ultimate 64 with the picosid support, the menu's picosid page has the profile, the
autoconfig profiles and **Paddles** (Commodore or Atari).
