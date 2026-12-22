; picoconf: the picosid configuration tool for the C64 (docs/config-protocol.md).
;
; Main screen: the board's model and profile (read back with command $08), each model's
; default profile, the profile list (the board's model's profiles only: the averages
; first, then the single chips, each part from light to dark; CRSR up/down; RETURN plays
; the profile under the cursor and makes it the default for its model: 6581 or 8580),
; M switches the model (to the other model's default), S saves the settings as the
; power-on defaults, D goes back to the defaults, P opens the paddle screen, Q or RUN/STOP
; quits to BASIC.
;
; Paddle screen: POTX/POTY of both control ports live, the POT modes (X/Y cycle them),
; the paddle range trim (+/-: -10..+10, ~2% of the scale a step) and the calibration
; (C: port 1, 2: port 2): each paddle turned to the end that should read 0, then the one
; that should read 255, each confirmed with SPACE or a paddle's fire button.
; ← goes back. It runs with interrupts off: the KERNAL's keyboard scan would switch the
; POT lines between the ports (CIA 1 port A bits 6/7).
;
; Build: 64tass -C -a -o picoconf.prg picoconf.asm
;
; Copyright 2026 Jarkko Lehti. GPL v2 or later.

; ---------------------------------------------------------------- hardware and KERNAL

SID_POTX    = $d419
SID_POTY    = $d41a
CFG_VALUE   = $d41d             ; the protocol's value register (answers: first byte)
CFG_COMMAND = $d41e             ; command register (answer: second byte)
CFG_KEY     = $d41f             ; key register (answer: third byte)
CIA1_PRA    = $dc00             ; keyboard columns out; bits 6/7 pick the POT port
CIA1_PRB    = $dc01             ; keyboard rows in; port 1's joystick/paddle fire
CIA1_DDRA   = $dc02
VIC_BORDER  = $d020
VIC_BG      = $d021
VIC_MEMSET  = $d018             ; the screen and character set addresses
MEMSET_MIXED = $17              ; screen $0400, characters $1800: the upper/lower case set
MEMSET_UPPER = $15              ; screen $0400, characters $1000: upper case/graphics
SCREEN      = $0400
COLORRAM    = $d800
JIFFY_LO    = $a2               ; the KERNAL's jiffy clock, low byte (60 Hz)
GETIN       = $ffe4
CHROUT      = $ffd2

; BASIC's own colours, restored on quitting
BASIC_BORDER = 14               ; light blue
BASIC_BG     = 6                ; blue

; the main screen's keys as GETIN returns them (PETSCII)
PET_DOWN     = $11              ; CRSR down
PET_UP       = $91              ; CRSR up
PET_RETURN   = $0d
PET_STOP     = $03              ; RUN/STOP
PET_CLR      = $93              ; clear screen (CHROUT)
PET_S        = $53
PET_D        = $44
PET_M        = $4d
PET_P        = $50
PET_Q        = $51
PET_Y        = $59

; the paddle screen's keys, read straight from the keyboard matrix (interrupts are off
; there): the column select for CIA 1 port A and the row bit on port B (key_down's A, X)
KB_COL2      = $fb              ; column 2: C (row bit 4), X (row bit 7)
KB_COL3      = $f7              ; column 3: Y (row bit 1)
KB_COL5      = $df              ; column 5: + (row bit 0), - (row bit 3)
KB_COL7      = $7f              ; column 7: ← (row bit 1), 2 (row bit 3), SPACE (row bit 4)
KB_ROW_C     = $10
KB_ROW_X     = $80
KB_ROW_Y     = $02
KB_ROW_PLUS  = $01
KB_ROW_MINUS = $08
KB_ROW_BACK  = $02              ; ←
KB_ROW_2     = $08
KB_ROW_SPACE = $10

; a paddle's fire button is a joystick line: POT X's on left (bit 2), POT Y's on right
; (bit 3); port 1's on CIA 1 port B, port 2's on port A
FIRE_BITS    = $0c

; the protocol (docs/config-protocol.md)
CMD_PROFILE  = $01
CMD_SAVE     = $02
CMD_POT_X    = $04
CMD_POT_Y    = $05
CMD_POT_RAW  = $06
CMD_SHOW     = $08
CMD_MODEL    = $0a              ; 0: 6581, 1: 8580 (that model's default profile plays)
CMD_POT_TRIM = $0d              ; the paddle range trim, -10..+10 (a signed byte)
CMD_CAL      = $10              ; $10-$17: X min, X max, Y min, Y max, low byte first
CMD_DEFAULTS = $7f
SAVE_MAGIC   = $a5
DEFAULTS_MAGIC = $5a
SHOW_PROFILE = 0
SHOW_POT_X   = 2
SHOW_POT_Y   = 3
SHOW_CAL     = 5                ; 5-12: the calibration bytes, as commands $10-$17
SHOW_COUNT   = 13
SHOW_MODEL   = 14               ; 14-16: the model, the 6581's and the 8580's default
SHOW_DEF6581 = 15
SHOW_DEF8580 = 16
NO_DEFAULT   = $ff              ; def6581/def8580: a firmware without the models
SHOW_POT_TRIM = 18
TRIM_MAX     = 10
ANSWER_SIGN  = $50              ; 'P' in ASCII: every answer's first byte
POT_MODES    = 4
CAL_BYTES    = 8                ; the calibration: 4 raw values of 16 bits

; the model as identify reports it (ASCII), kept in `model`
MODEL_6581   = $36              ; '6'
MODEL_8580   = $38              ; '8'
MODEL_NONE   = $20              ; ' ': no picosid found

; the POT port select values for CIA 1 port A (bit 6: port 1, bit 7: port 2)
PORT1_SELECT = $7f
PORT2_SELECT = $bf

; ---------------------------------------------------------------- zero page

ptr     = $fb                   ; a string or table pointer
scr     = $fd                   ; a screen address (print_*)

; ---------------------------------------------------------------- screen layout

; main screen (rows; text starts at column 1)
BOARD_ROW    = 2                ; the board's model and profile
DEFAULTS_ROW = 3                ; the models' defaults
LIST_ROW    = 4                 ; the profile list's first row
LIST_ROWS   = 17                ; and its height
STATUS_ROW  = 22
HELP_ROW    = 23                ; two rows of key help
LIST_NUM_COL   = 3              ; a list row: '+' at column 0, '*' at 1, then the number,
LIST_NAME_COL  = 7              ; the name
LIST_CLASS_COL = 35             ; and the filter's class

; paddle screen (rows)
PAD_PORTS_ROW  = 3              ; "Port 1  Port 2"
PAD_VALUES_ROW = 5              ; the live POTX/POTY values
PAD_PORT2_COL  = 21             ; port 2's values (port 1's at column 1)
PAD_MODE_ROW   = 7              ; the POT X mode, the POT Y mode below
PAD_CAL_ROW    = 10             ; the X calibration, the Y calibration below
PAD_TRIM_ROW   = 13
PAD_PROMPT_ROW = STATUS_ROW-4   ; the calibration's prompts and its result
PAD_HELP_ROW   = 20             ; the trim's help (a firmware with the trim), then 3 rows

TITLE_COLOR = 3                 ; cyan
TEXT_COLOR  = 15                ; light grey
MARK_COLOR  = 7                 ; yellow: the active profile

; screen codes for the upper/lower case set: a-z $01-$1a, A-Z $41-$5a, the rest as ASCII
        .enc "mixed"
        .cdef " ?", $20
        .cdef "@@", $00
        .cdef "az", $01
        .cdef "AZ", $41
        .cdef "[[", $1b
        .cdef "]]", $1d
        .cdef "^^", $1e         ; the up arrow
        .cdef "__", $1f         ; the left arrow

; ---------------------------------------------------------------- BASIC stub

        * = $0801
        .word basic_end, 10     ; 10 SYS 2061
        .byte $9e
        .text "2061"
        .byte 0
; the next line's link: 0, the end of the program; start follows at $080d = 2061
basic_end
        .word 0

; ---------------------------------------------------------------- start

; Sets up the screen, finds the board, reads its settings, then runs the main screen
; (falls through into main_loop).
start
        ; black border and background, the upper/lower case set
        lda #0
        sta VIC_BORDER
        sta VIC_BG
        lda #MEMSET_MIXED
        sta VIC_MEMSET
        ; the board, then the cursor on the active profile's row, the window around it
        jsr read_board
        jsr active_row
        sta cursor
        lda #0
        sta list_top
        jsr scroll_to_cursor
        jsr draw_main

; The main screen's key loop (the KERNAL's IRQ scans the keyboard). The key handlers
; below are its local labels; each ends with jmp main_loop.
main_loop
        jsr GETIN
        beq main_loop
        cmp #PET_DOWN
        beq _down
        cmp #PET_UP
        beq _up
        cmp #PET_RETURN
        beq _use
        cmp #PET_S
        beq _save
        cmp #PET_D
        beq _to_defaults
        cmp #PET_M
        beq _to_model
        cmp #PET_P
        beq _to_paddles
        cmp #PET_Q
        beq _to_quit
        cmp #PET_STOP
        beq _to_quit
        bne main_loop           ; any other key (always taken: A isn't $03 here)
        ; the handlers out of a branch's reach
_to_paddles
        jmp _paddles
_to_model
        jmp _model
_to_defaults
        jmp _defaults
_to_quit
        jmp quit

; the cursor one profile down / up (the list scrolls along)
_down
        ldx cursor
        inx
        cpx row_count
        bcs main_loop
        stx cursor
        jmp _moved
_up
        ldx cursor
        beq main_loop
        dex
        stx cursor
_moved
        jsr scroll_to_cursor
        jsr draw_list
        jmp main_loop

; RETURN: the profile under the cursor. The board builds it (~1.2 s, the sound stops
; meanwhile); then the model and the profile are read back.
_use
        lda #<msg_building
        ldy #>msg_building
        jsr status
        ldx cursor
        lda rows,x              ; the row's profile
        tax
        lda #CMD_PROFILE
        jsr send_command
        lda #90                 ; 1.5 s
        jsr wait_jiffies
        jsr read_board
        jsr draw_main
        lda #<msg_switched
        ldy #>msg_switched
        ldx def6581             ; a firmware with the models: say what else changed
        cpx #NO_DEFAULT
        beq +
        lda #<msg_default
        ldy #>msg_default
+       jsr status
        jmp main_loop

; S: the settings as the power-on defaults
_save
        lda #CMD_SAVE
        ldx #SAVE_MAGIC
        jsr send_command
        lda #<msg_saved
        ldy #>msg_saved
        jsr status
        jmp main_loop

; D: the firmware's defaults (after a Y), not saved until S
_defaults
        lda #<msg_sure
        ldy #>msg_sure
        jsr status
-       jsr GETIN
        beq -
        cmp #PET_Y
        bne _not_sure
        lda #CMD_DEFAULTS
        ldx #DEFAULTS_MAGIC
        jsr send_command
        lda #90
        jsr wait_jiffies        ; the default profile may need a build
        ; the model may have changed too: read everything back, the cursor on the active
        ; profile
        jsr read_board
        jsr active_row
        sta cursor
        jsr scroll_to_cursor
        jsr draw_main
        lda #<msg_defaults
        ldy #>msg_defaults
        jsr status
        jmp main_loop
        ; any other key: no, the question cleared
_not_sure
        lda #<msg_empty
        ldy #>msg_empty
        jsr status
        jmp main_loop

; M: the other model, its default profile (a build, as RETURN's); firmwares without the
; models don't know the command
_model
        ; no models (or no board): say so, send nothing
        lda def6581
        cmp #NO_DEFAULT
        bne +
        lda #<msg_no_models
        ldy #>msg_no_models
        jsr status
        jmp main_loop
+       lda #<msg_building
        ldy #>msg_building
        jsr status
        ; the command's value: the model we don't have now
        ldx #1                  ; 6581 now: to the 8580
        lda model
        cmp #MODEL_8580
        bne +
        ldx #0
+       lda #CMD_MODEL
        jsr send_command
        lda #90                 ; 1.5 s
        jsr wait_jiffies
        ; the list is now the other model's: rebuilt by read_board, the cursor on the
        ; new active profile
        jsr read_board
        jsr active_row
        sta cursor
        jsr scroll_to_cursor
        jsr draw_main
        lda #<msg_switched
        ldy #>msg_switched
        jsr status
        jmp main_loop

; P: the paddle screen, then this screen drawn again
_paddles
        jsr paddle_screen
        jsr draw_main
        jmp main_loop

; Q, RUN/STOP: back to BASIC with its own character set and a clear screen.
; Returns from the SYS (through CHROUT's rts).
quit
        lda #MEMSET_UPPER
        sta VIC_MEMSET
        lda #BASIC_BORDER
        sta VIC_BORDER
        lda #BASIC_BG
        sta VIC_BG
        lda #PET_CLR
        jmp CHROUT              ; CHROUT, then the SYS returns

; ---------------------------------------------------------------- the protocol

; Writes the key "grue" (ASCII) to $D41F: the next command and value run.
; Clobbers A, X.
send_key
        ldx #0
-       lda key_bytes,x
        sta CFG_KEY
        inx
        cpx #4
        bne -
        rts
; the protocol's key, in the order it is written: "grue" in ASCII (4 bytes)
key_bytes
        .byte $67, $72, $75, $65

; Sends a command: the key, the command, the value.
; A: command, X: value. Clobbers A, X, Y.
send_command
        tay                     ; the command in Y, the value on the stack: send_key
        txa                     ; clobbers A and X
        pha
        jsr send_key
        sty CFG_COMMAND
        pla
        sta CFG_VALUE           ; the command runs now
        rts

; Identify: "PICOSID" (ASCII) to $D41D, then polls $D41D/$D41E for 'P' and '6'/'8' (the
; answer comes up to ~30 us later; a real SID reads the bus value, 'D', on all three).
; Out: carry clear and A = '6'/'8' (ASCII), or carry set: no picosid. Clobbers X, Y.
identify
        ldx #0
-       lda id_string,x
        sta CFG_VALUE
        inx
        cpx #7
        bne -
        ; up to 16 x 256 polls of 14 cycles (~60 ms without an answer; the answer takes
        ; ~30 us)
        ldx #0
        ldy #16
_poll
        lda CFG_VALUE
        cmp #ANSWER_SIGN
        bne _again
        lda CFG_COMMAND
        cmp #MODEL_6581
        beq _found
        cmp #MODEL_8580
        beq _found
_again
        dex
        bne _poll
        dey
        bne _poll
        sec
        rts
_found
        clc
        rts
; the identify string, written to $D41D (7 bytes)
id_string
        .byte $50, $49, $43, $4f, $53, $49, $44     ; "PICOSID" in ASCII

; Reads a setting with command $08: polls for 'P' and the item on $D41D/$D41E, then the
; value is on $D41F.
; A: item. Out: carry clear and A = the value, or carry set: no answer.
; Clobbers X, Y, item.
show_item
        sta item
        tax
        lda #CMD_SHOW
        jsr send_command
        ldx #0                  ; up to 16 x 256 polls, as identify's
        ldy #16
_poll
        lda CFG_VALUE
        cmp #ANSWER_SIGN
        bne _again
        lda CFG_COMMAND
        cmp item
        beq _found
_again
        dex
        bne _poll
        dey
        bne _poll
        sec
        rts
_found
        lda CFG_KEY
        clc
        rts

; Reads the board: the model (identify), the profile count, the active profile and the
; models' defaults, then builds the list's rows (falls through into make_rows).
; Out: model (MODEL_NONE if none), profile_count (the tool's own list if no board),
; active, def6581/def8580 (NO_DEFAULT: no board, or a firmware without the models), rows,
; row_count. Clobbers A, X, Y, item.
read_board
        jsr identify
        bcc +
        lda #MODEL_NONE         ; no picosid
+       sta model
        ; what's assumed until the board says otherwise
        lda #NAMES
        sta profile_count
        lda #0
        sta active
        lda #NO_DEFAULT
        sta def6581
        sta def8580
        lda model
        cmp #MODEL_NONE
        beq _done
        ; the profile count (if the board answers), then the active profile
        lda #SHOW_COUNT
        jsr show_item
        bcs +
        cmp #NAMES              ; a newer firmware's extra profiles: no names here
        bcs +
        sta profile_count
+       lda #SHOW_PROFILE
        jsr show_item
        bcs _done
        sta active
        ; the defaults: both, or neither (an older firmware doesn't answer). tax and pla
        ; leave the carry alone: bcs still sees the second show_item's
        lda #SHOW_DEF6581
        jsr show_item
        bcs _done
        pha
        lda #SHOW_DEF8580
        jsr show_item
        tax
        pla
        bcs _done
        sta def6581
        stx def8580
_done
        ; fall through: the list's rows

; The list's rows: the profiles in picoconf's order (`order`), those the board has, and
; only the board's model's (M switches the model). A firmware without the models (no M),
; or no board: every profile.
; Out: rows, row_count. Clobbers A, X, Y.
make_rows
        ; the part of `order` to use: X its start, A its end
        ldx #0                  ; the whole list
        lda #NAMES
        ldy def6581
        cpy #NO_DEFAULT
        beq _range
        ldy model
        cpy #MODEL_8580
        bne +
        ldx #ORDER_8580         ; the 8580s
        bne _range              ; (always taken: ORDER_8580 isn't 0)
+       lda #ORDER_8580         ; the 6581s
_range
        ; copy that part to rows, without the profiles the board doesn't have
        sta row_end
        ldy #0
-       lda order,x
        cmp profile_count
        bcs +
        sta rows,y
        iny
+       inx
        cpx row_end
        bne -
        sty row_count
        rts

; The active profile's row (0 if it isn't in the list).
; Out: A. Clobbers X.
active_row
        ; search from the last row down; bmi ends it after row 0 (the list has fewer
        ; than 128 rows, and none at all gives row 0)
        ldx row_count
-       dex
        bmi +
        lda rows,x
        cmp active
        bne -
        txa
        rts
+       lda #0
        rts

; ---------------------------------------------------------------- the main screen

; Keeps the cursor inside the list window: list_top follows it.
; Clobbers A.
scroll_to_cursor
        lda cursor
        cmp list_top
        bcs +
        sta list_top            ; above the window
+       lda list_top
        clc
        adc #LIST_ROWS-1
        cmp cursor
        bcs +
        lda cursor              ; below: the cursor on the last row
        sec
        sbc #LIST_ROWS-1
        sta list_top
+       rts

; Draws the whole main screen: the title, the board, the models' defaults, the help and
; the list. Clobbers A, X, Y, ptr, scr.
draw_main
        ; a clear screen, the title on row 0
        jsr clear_screen
        ldx #0
        ldy #1
        lda #<txt_title
        sta ptr
        lda #>txt_title
        sta ptr+1
        jsr print_at
        ; the title row in cyan
        ldx #39
        lda #TITLE_COLOR
-       sta COLORRAM,x
        dex
        bpl -
        ; row 2: the board (or "No picosid found")
        ldx #BOARD_ROW
        ldy #1
        lda model
        cmp #MODEL_NONE
        bne _board
        lda #<txt_no_board
        sta ptr
        lda #>txt_no_board
        sta ptr+1
        jsr print_at
        jmp _help
_board
        lda #<txt_board
        sta ptr
        lda #>txt_board
        sta ptr+1
        jsr print_at
        ; then the model ("6581" or "8580") and the active profile's number
        lda #<txt_6581
        ldy #>txt_6581
        ldx model
        cpx #MODEL_8580
        bne +
        lda #<txt_8580
        ldy #>txt_8580
+       sta ptr
        sty ptr+1
        jsr print
        lda #<txt_board2
        sta ptr
        lda #>txt_board2
        sta ptr+1
        jsr print
        lda active
        jsr print_dec
        ; row 3: the models' defaults (a firmware with the models)
        lda def6581
        cmp #NO_DEFAULT
        beq _help
        ldx #DEFAULTS_ROW
        ldy #1
        lda #<txt_defaults
        sta ptr
        lda #>txt_defaults
        sta ptr+1
        jsr print_at
        lda def6581
        jsr print_dec
        lda #<txt_defaults2
        sta ptr
        lda #>txt_defaults2
        sta ptr+1
        jsr print
        lda def8580
        jsr print_dec
_help
        ; the key help on the last two rows, then the list
        ldx #HELP_ROW
        ldy #1
        lda #<txt_help1
        sta ptr
        lda #>txt_help1
        sta ptr+1
        jsr print_at
        ldx #HELP_ROW+1
        ldy #1
        lda #<txt_help2
        sta ptr
        lda #>txt_help2
        sta ptr+1
        jsr print_at
        jmp draw_list

; Draws the profile list window: number, name and the filter's class (light / mid / dark),
; the cursor's row reversed, the active profile marked with '*' in yellow, the models'
; default profiles with '+'.
; Clobbers A, X, Y, ptr, scr, line, shown_row, shown.
draw_list
        lda #0
        sta line
_line
        ; the row's screen and colour addresses
        lda line
        clc
        adc #LIST_ROW
        tax
        ldy #0
        jsr locate
        ; clear the row
        ldy #39
        lda #$20
-       sta (scr),y
        dey
        bpl -
        ; the profile on this row (none past the end)
        lda line
        clc
        adc list_top
        sta shown_row
        cmp row_count
        bcc +
        jmp _next               ; past the end: an empty row (too far for a branch)
+       tax
        lda rows,x
        sta shown
        ; '+' for a model's default (column 0), '*' for the active one (column 1)
        cmp def6581
        beq _default
        cmp def8580
        bne +
_default
        ldy #0
        lda #$2b                ; '+'
        sta (scr),y
        lda shown
+       cmp active
        bne +
        ldy #1
        lda #$2a                ; '*'
        sta (scr),y
+       ; the number at column 3
        lda scr
        clc
        adc #LIST_NUM_COL
        sta scr
        bcc +
        inc scr+1
+       lda shown
        jsr print_dec
        ; the name at column 7 (print_dec left scr after its 3 digits)
        lda scr
        clc
        adc #LIST_NAME_COL-LIST_NUM_COL-3
        sta scr
        bcc +
        inc scr+1
+       ldx shown
        lda name_lo,x
        sta ptr
        lda name_hi,x
        sta ptr+1
        jsr print
        ; the filter's class at column 35
        ldx shown
        ldy profile_class,x
        lda class_lo,y
        sta ptr
        lda class_hi,y
        sta ptr+1
        lda line
        clc
        adc #LIST_ROW
        tax
        ldy #LIST_CLASS_COL
        jsr locate
        jsr print
        ; the colours: yellow for the active profile, else grey
        lda line
        clc
        adc #LIST_ROW
        tax
        ldy #0
        jsr locate
        jsr row_color
        ; the cursor's row in reverse (bit 7 of each screen code; scr is the row's start)
        lda shown_row
        cmp cursor
        bne _next
        ldy #39
-       lda (scr),y
        ora #$80
        sta (scr),y
        dey
        bpl -
_next
        ; the next window row, until all LIST_ROWS are drawn
        inc line
        lda line
        cmp #LIST_ROWS
        beq +
        jmp _line
+       rts

; Colours a list row (scr: its start): MARK_COLOR for the active profile (shown), else
; TEXT_COLOR. scr is the same on return. Clobbers A, Y.
row_color
        ; scr's high byte moved to the colour RAM: it is the screen + $d400, so the low
        ; byte stays as it is
        lda scr+1
        pha
        clc
        adc #>(COLORRAM-SCREEN)
        sta scr+1
        ; the colour, then 40 cells of it
        lda #TEXT_COLOR
        ldy shown
        cpy active
        bne +
        lda #MARK_COLOR
+       ldy #39
-       sta (scr),y
        dey
        bpl -
        ; scr back on the screen row
        pla
        sta scr+1
        rts

; ---------------------------------------------------------------- the paddle screen

; The paddle screen: live values, the modes, the calibration. Returns on ←.
; Interrupts off while it runs (see the top). Clobbers A, X, Y, ptr, scr and the paddle
; screen's variables.
paddle_screen
        sei
        lda #$ff                ; CIA 1 port A all outputs (fire_down changes it briefly)
        sta CIA1_DDRA
        jsr read_pot_settings
        jsr draw_paddles
        ; each pass: the values shown, then the keys checked; a key's action waits
        ; for its release, so one press is one step
_loop
        jsr show_pots
        ; ←: back: no keyboard column selected, interrupts on again (the KERNAL's
        ; keyboard scan takes over)
        lda #KB_COL7
        ldx #KB_ROW_BACK
        jsr key_down
        beq +
        jsr wait_release
        lda #$ff
        sta CIA1_PRA
        cli
        rts
+       ; X / Y: the next POT mode for that axis
        lda #KB_COL2
        ldx #KB_ROW_X
        jsr key_down
        beq +
        ldx #0
        jsr next_mode
        jmp _loop
+       lda #KB_COL3
        ldx #KB_ROW_Y
        jsr key_down
        beq +
        ldx #1
        jsr next_mode
        jmp _loop
+       ; + / -: the paddle range trim one step up / down (+: column 5 row 0, -: row 3)
        lda #KB_COL5
        ldx #KB_ROW_PLUS
        jsr key_down
        beq +
        lda #1
        jsr trim_step
        jmp _loop
+       lda #KB_COL5
        ldx #KB_ROW_MINUS
        jsr key_down
        beq +
        lda #$ff
        jsr trim_step
        jmp _loop
+       ; C / 2: calibrate port 1 / port 2
        lda #KB_COL2
        ldx #KB_ROW_C
        jsr key_down
        beq +
        lda #PORT1_SELECT
        jsr calibrate
        jmp _loop
+       lda #KB_COL7
        ldx #KB_ROW_2
        jsr key_down
        bne +
        jmp _loop
+       lda #PORT2_SELECT
        jsr calibrate
        jmp _loop

; The paddle range trim one step (A: 1 up, $ff down), kept in -10..+10, sent and shown.
; A firmware without the trim (trim_known 0): nothing. Clobbers A, X, Y, trim_delta.
trim_step
        ldx trim_known
        beq _done
        sta trim_delta          ; wait_release clobbers A
        jsr wait_release
        ; the new value; one step past either end is dropped
        lda trim_delta
        clc
        adc pot_trim
        cmp #TRIM_MAX+1         ; +11: too far up
        beq _done
        cmp #$100-TRIM_MAX-1    ; -11: too far down
        beq _done
        sta pot_trim
        tax
        lda #CMD_POT_TRIM
        jsr send_command
        jsr draw_paddles
_done
        rts

; The next POT mode for an axis, sent and shown.
; X: 0 = X, 1 = Y. Clobbers A, X, Y.
next_mode
        txa                     ; the axis kept: wait_release returns with X = 0
        pha
        jsr wait_release
        pla
        tax
        ; the mode after this one, back to 0 after the last
        lda pot_mode,x
        clc
        adc #1
        cmp #POT_MODES
        bcc +
        lda #0
+       sta pot_mode,x
        ; send_command wants the command (CMD_POT_X + axis) in A and the mode in X:
        ; the two swapped through the stack and Y
        pha
        txa
        clc
        adc #CMD_POT_X
        tay
        pla
        tax
        tya
        jsr send_command
        jsr draw_paddles
        rts

; Reads the POT modes, the range trim and the calibration from the board (when there is
; one). The modes and the calibration bytes are stored without checking for an answer.
; Out: pot_mode, pot_trim, trim_known, cal_bytes. Clobbers A, X, Y, item, cal_index.
read_pot_settings
        lda model
        cmp #MODEL_NONE
        beq _done
        lda #SHOW_POT_X
        jsr show_item
        sta pot_mode
        lda #SHOW_POT_Y
        jsr show_item
        sta pot_mode+1
        ; the trim: an older firmware doesn't answer (trim_known stays 0)
        lda #0
        sta trim_known
        sta pot_trim
        lda #SHOW_POT_TRIM
        jsr show_item
        bcs +
        sta pot_trim
        inc trim_known
+       ; the 8 calibration bytes: items 5-12, in the order of commands $10-$17
        lda #0
        sta cal_index
-       lda cal_index
        clc
        adc #SHOW_CAL
        jsr show_item
        ldx cal_index
        sta cal_bytes,x
        inc cal_index
        lda cal_index
        cmp #CAL_BYTES
        bne -
_done
        rts

; Draws the paddle screen's fixed text, the modes and the calibration.
; Clobbers A, X, Y, ptr, scr, cal_index.
draw_paddles
        ; the title in cyan, the ports' headings
        jsr clear_screen
        ldx #0
        ldy #1
        lda #<txt_paddles
        sta ptr
        lda #>txt_paddles
        sta ptr+1
        jsr print_at
        ldx #39
        lda #TITLE_COLOR
-       sta COLORRAM,x
        dex
        bpl -
        ldx #PAD_PORTS_ROW
        ldy #1
        lda #<txt_ports
        sta ptr
        lda #>txt_ports
        sta ptr+1
        jsr print_at
        ; the modes
        ldx #PAD_MODE_ROW
        ldy #1
        lda #<txt_mode_x
        sta ptr
        lda #>txt_mode_x
        sta ptr+1
        jsr print_at
        lda pot_mode
        jsr print_mode
        ldx #PAD_MODE_ROW+1
        ldy #1
        lda #<txt_mode_y
        sta ptr
        lda #>txt_mode_y
        sta ptr+1
        jsr print_at
        lda pot_mode+1
        jsr print_mode
        ; the calibration (raw, hex): X min, X max, Y min, Y max
        ldx #PAD_CAL_ROW
        ldy #1
        lda #<txt_cal_x
        sta ptr
        lda #>txt_cal_x
        sta ptr+1
        jsr print_at
        ldx #0
        jsr print_cal_pair
        ldx #PAD_CAL_ROW+1
        ldy #1
        lda #<txt_cal_y
        sta ptr
        lda #>txt_cal_y
        sta ptr+1
        jsr print_at
        ldx #4
        jsr print_cal_pair
        ; the range trim and its help (a firmware that has it)
        lda trim_known
        beq _help
        ldx #PAD_TRIM_ROW
        ldy #1
        lda #<txt_trim
        sta ptr
        lda #>txt_trim
        sta ptr+1
        jsr print_at
        jsr print_trim
        lda #<txt_trim2
        sta ptr
        lda #>txt_trim2
        sta ptr+1
        jsr print
        ldx #PAD_HELP_ROW
        ldy #1
        lda #<txt_phelp0
        sta ptr
        lda #>txt_phelp0
        sta ptr+1
        jsr print_at
_help
        ; the other keys' help, three rows
        ldx #PAD_HELP_ROW+1
        ldy #1
        lda #<txt_phelp1
        sta ptr
        lda #>txt_phelp1
        sta ptr+1
        jsr print_at
        ldx #PAD_HELP_ROW+2
        ldy #1
        lda #<txt_phelp2
        sta ptr
        lda #>txt_phelp2
        sta ptr+1
        jsr print_at
        ldx #PAD_HELP_ROW+3
        ldy #1
        lda #<txt_phelp3
        sta ptr
        lda #>txt_phelp3
        sta ptr+1
        jsr print_at
        rts

; Prints "min $xxxx max $xxxx" from cal_bytes (at the screen position scr).
; X: 0 for X, 4 for Y. Clobbers A, X, Y, ptr, cal_index.
print_cal_pair
        stx cal_index           ; X is lost in print and print_hex
        ; min: the high byte first
        lda #<txt_min
        sta ptr
        lda #>txt_min
        sta ptr+1
        jsr print
        ldx cal_index
        lda cal_bytes+1,x
        jsr print_hex
        ldx cal_index
        lda cal_bytes,x
        jsr print_hex
        ; max, the same
        lda #<txt_max
        sta ptr
        lda #>txt_max
        sta ptr+1
        jsr print
        ldx cal_index
        lda cal_bytes+3,x
        jsr print_hex
        ldx cal_index
        lda cal_bytes+2,x
        jmp print_hex

; Prints pot_trim signed: "+3", "-10", "0". Clobbers A, X, Y.
print_trim
        lda pot_trim
        beq _digits             ; 0: no sign
        bpl _plus
        lda #$2d                ; '-'
        jsr put_char
        lda #0
        sec
        sbc pot_trim            ; the magnitude
        jmp _digits
_plus
        lda #$2b                ; '+'
        jsr put_char
        lda pot_trim
_digits
        ; 0-10: one digit, or "1" and the rest
        cmp #10
        bcc +
        sbc #10                 ; carry set here: 10 -> "1" and "0"
        pha
        lda #$31                ; '1'
        jsr put_char
        pla
+       ora #$30
        jmp put_char

; Prints a POT mode's name. A: the mode. Clobbers A, X, Y, ptr.
print_mode
        tax
        lda mode_lo,x
        sta ptr
        lda mode_hi,x
        sta ptr+1
        jmp print

; Shows POTX/POTY of both ports (row 5), decimal; in the raw readout, 4 hex digits.
; Clobbers A, X, Y, scr, pot_x, pot_y.
show_pots
        lda #PORT1_SELECT
        jsr read_pots
        ldx #PAD_VALUES_ROW
        ldy #1
        jsr show_pot_pair
        lda #PORT2_SELECT
        jsr read_pots
        ldx #PAD_VALUES_ROW
        ldy #PAD_PORT2_COL
        jmp show_pot_pair

; Prints "X nnn Y nnn" (or raw hex) at row X, column Y from pot_x/pot_y.
; Clobbers A, X, Y, scr.
show_pot_pair
        ; "X ", the X value, " Y ", the Y value
        jsr locate
        lda #$58                ; 'X' (the upper/lower set)
        jsr put_char
        lda #$20
        jsr put_char
        lda pot_x
        ldx pot_x+1
        jsr print_pot
        lda #$20
        jsr put_char
        lda #$59                ; 'Y'
        jsr put_char
        lda #$20
        jsr put_char
        lda pot_y
        ldx pot_y+1
        jmp print_pot

; A pot value: decimal (A) normally, hex (X high, A low) in the raw readout.
; Clobbers A, X, Y, scr.
print_pot
        ldy raw_mode
        bne +
        jsr print_dec
        lda #$20                ; the hex form's width
        jmp put_char
+       pha
        txa
        jsr print_hex
        pla
        jmp print_hex

; Reads POTX/POTY with the POT lines on a port. The SID measures every 512 cycles: after
; the switch, ~1100 cycles for a whole measurement on the new port. In the raw readout the
; register gives the high byte, then (read again within 8 cycles) the low byte (the
; protocol's planned raw read: docs/config-protocol.md, Reading).
; A: PORT1_SELECT / PORT2_SELECT. Out: pot_x, pot_y (low byte, high byte). Clobbers A, X.
read_pots
        sta CIA1_PRA
        ldx #220                ; 220 x 5 cycles
-       dex
        bne -
        lda raw_mode
        bne _raw
        ; normal: one byte each, the high bytes 0
        lda SID_POTX
        sta pot_x
        lda SID_POTY
        sta pot_y
        lda #0
        sta pot_x+1
        sta pot_y+1
        rts
_raw
        lda SID_POTX            ; the high byte, then the low one 4 cycles later
        ldx SID_POTX
        sta pot_x+1
        stx pot_x
        lda SID_POTY
        ldx SID_POTY
        sta pot_y+1
        stx pot_y
        rts

; The calibration of one port: the raw readout on, each paddle to its 0 end and its 255
; end (SPACE or a paddle fire button, either port's), then the values sent, both axes
; "calibrated", the raw readout off. ← cancels (the raw readout off, nothing sent).
; This is the protocol's design: the firmware doesn't use the raw readout or the
; calibration values yet (docs/config-protocol.md, POT modes and calibration).
; A: PORT1_SELECT / PORT2_SELECT. Clobbers A, X, Y, ptr, scr and the paddle variables.
calibrate
        ; the raw readout on, at the board and here (read_pots reads 16 bits)
        sta cal_port
        jsr wait_release
        lda #CMD_POT_RAW
        ldx #1
        jsr send_command
        lda #1
        sta raw_mode
        lda #0
        sta cal_index
_step
        ; the prompt for this step (X 0 end, X 255 end, Y 0 end, Y 255 end)
        ldx #PAD_PROMPT_ROW
        ldy #1
        jsr locate
        jsr clear_row
        ldx cal_index
        lda step_lo,x
        sta ptr
        lda step_hi,x
        sta ptr+1
        jsr print
_wait
        jsr show_pots
        ; ←: cancel
        lda #KB_COL7
        ldx #KB_ROW_BACK
        jsr key_down
        beq +
        jmp _cancel
+       ; SPACE or a paddle's fire button (port 1: CIA 1 port B, port 2: port A, bits 2/3)
        lda #KB_COL7
        ldx #KB_ROW_SPACE
        jsr key_down
        bne _take
        jsr fire_down
        beq _wait
_take
        ; this step's value: the axis's raw reading on the port
        lda cal_port
        jsr read_pots
        lda cal_index
        asl a
        tax                     ; cal_bytes offset: step * 2 (X min, X max, Y min, Y max)
        lda cal_index
        cmp #2
        bcs _y
        ; steps 0 and 1: POT X
        lda pot_x
        sta cal_bytes,x
        lda pot_x+1
        sta cal_bytes+1,x
        jmp _stored
        ; steps 2 and 3: POT Y
_y
        lda pot_y
        sta cal_bytes,x
        lda pot_y+1
        sta cal_bytes+1,x
_stored
        ; the key or button let go first, then the next step
        jsr wait_release
        jsr wait_fire_release
        inc cal_index
        lda cal_index
        cmp #4
        bne _step
        ; all four: send them ($10-$17, each pair low byte first: a pair applies with its
        ; high byte), both axes calibrated, the raw readout off
        lda #0
        sta cal_index
-       ldx cal_index
        lda cal_bytes,x
        tax
        lda cal_index
        clc
        adc #CMD_CAL
        jsr send_command
        inc cal_index
        lda cal_index
        cmp #CAL_BYTES
        bne -
        ; both axes to mode 1 (calibrated), here and at the board
        lda #1
        sta pot_mode
        sta pot_mode+1
        lda #CMD_POT_X
        ldx #1
        jsr send_command
        lda #CMD_POT_Y
        ldx #1
        jsr send_command
        jsr raw_off
        ; the screen with the new values, "Calibrated" on the prompt's row
        jsr draw_paddles
        ldx #PAD_PROMPT_ROW
        ldy #1
        lda #<msg_calibrated
        sta ptr
        lda #>msg_calibrated
        sta ptr+1
        jmp print_at
_cancel
        jsr wait_release
        jsr raw_off
        jsr read_pot_settings   ; the values as the board has them
        jmp draw_paddles

; The raw readout off, at the board and here. Clobbers A, X, Y.
raw_off
        lda #CMD_POT_RAW
        ldx #0
        jsr send_command
        lda #0
        sta raw_mode
        rts

; ---------------------------------------------------------------- keys (interrupts off)

; Is a key down? A: the column select for CIA 1 port A, X: the row bit on port B.
; Out: Z clear (bne) if down. Clobbers A, X, key_bit.
; Port 1's joystick lines are on port B too, low in any column (its POT Y paddle's fire
; button is bit 3, the - key's row): a row bit that is also low with no column selected
; is that, not a key, and counts as up. (POT port select: read_pots sets its own.)
key_down
        stx key_bit
        ldx #$ff                ; no column: port B shows port 1's joystick lines only
        stx CIA1_PRA
        ldx CIA1_PRB
        sta CIA1_PRA            ; the key's column
        txa
        and key_bit             ; the row bit kept only if no joystick line holds it low
        sta key_bit
        lda CIA1_PRB
        eor #$ff                ; down = 1
        and key_bit
        rts

; Is a paddle fire button down (port 1 or 2, either paddle)? Out: Z clear if so.
; Clobbers A, X.
fire_down
        lda #$ff                ; no keyboard column: port B shows port 1's buttons only
        sta CIA1_PRA
        lda CIA1_PRB
        eor #$ff
        and #FIRE_BITS
        bne +
        lda #$00                ; port 2's buttons on port A, as inputs for the read
        sta CIA1_DDRA
        lda CIA1_PRA
        ldx #$ff                ; port A back to outputs
        stx CIA1_DDRA
        eor #$ff
        and #FIRE_BITS
+       rts

; Waits until no key is down (all columns selected), then ~20 ms against bounce.
; Port 1's joystick lines count as keys here (a held port 1 fire button waits too).
; Out: X = 0, Y = 0 (from debounce). Clobbers A.
wait_release
        lda #0
        sta CIA1_PRA
-       lda CIA1_PRB
        cmp #$ff
        bne -
        jmp debounce

; Waits until no paddle fire button is down, then falls through into debounce.
; Out: X = 0, Y = 0. Clobbers A.
wait_fire_release
-       jsr fire_down
        bne -

; Waits ~20 ms (contact bounce after a key or button). Out: X = 0, Y = 0.
debounce
        ldx #0                  ; ~20 ms: 16 x 256 x 5 cycles
        ldy #16
-       dex
        bne -
        dey
        bne -
        rts

; ---------------------------------------------------------------- screen helpers

; Clears the screen, colour RAM to TEXT_COLOR. Clobbers A, X.
clear_screen
        ; four 256-byte passes; the last starts at $2e8 so that it ends at the 1000th
        ; cell ($3e7), short of the sprite pointers (it overlaps the third)
        ldx #0
-       lda #$20
        sta SCREEN,x
        sta SCREEN+$100,x
        sta SCREEN+$200,x
        sta SCREEN+$2e8,x
        lda #TEXT_COLOR
        sta COLORRAM,x
        sta COLORRAM+$100,x
        sta COLORRAM+$200,x
        sta COLORRAM+$2e8,x
        inx
        bne -
        rts

; Clears the row from scr on (40 characters). Clobbers A, Y.
clear_row
        ldy #39
        lda #$20
-       sta (scr),y
        dey
        bpl -
        rts

; scr = the screen address of row X, column Y. Clobbers A.
locate
        ; the row's start from the tables, then the column added (16 bits)
        lda row_lo,x
        sta scr
        lda row_hi,x
        sta scr+1
        tya
        clc
        adc scr
        sta scr
        bcc +
        inc scr+1
+       rts

; Prints the string at ptr at row X, column Y. Clobbers A, X, Y, scr.
print_at
        jsr locate
        ; (falls through)

; Prints the zero-terminated string at ptr at scr; scr moves past it. Clobbers A, Y.
print
        ldy #0
-       lda (ptr),y
        beq _end
        sta (scr),y
        iny
        bne -
_end
        ; scr past the string: + its length (in Y)
        tya
        clc
        adc scr
        sta scr
        bcc +
        inc scr+1
+       rts

; Puts one screen code at scr; scr moves on. Clobbers Y.
put_char
        ldy #0
        sta (scr),y
        inc scr
        bne +
        inc scr+1
+       rts

; Prints A in decimal, three digits (leading zeros as spaces) at scr; scr moves past them.
; Clobbers A, X, Y, digits.
print_dec
        ; the digits as '0'-'9' into digits: hundreds and tens by subtraction, the rest
        ; is the ones (inx never wraps: the bne is always taken)
        ldx #$30                ; hundreds: '0' + count
-       cmp #100
        bcc +
        sbc #100                ; carry set here
        inx
        bne -
+       stx digits
        ldx #$30
-       cmp #10
        bcc +
        sbc #10                 ; carry set here too
        inx
        bne -
+       stx digits+1
        ora #$30
        sta digits+2
        ; leading zeros as spaces (not the last digit)
        lda digits
        cmp #$30
        bne _out
        lda #$20
        sta digits
        lda digits+1
        cmp #$30
        bne _out
        lda #$20
        sta digits+1
_out
        lda digits
        jsr put_char
        lda digits+1
        jsr put_char
        lda digits+2
        jmp put_char

; Prints A as two hex digits (a-f in lower case) at scr; scr moves past them.
; Clobbers A, Y.
print_hex
        ; the high nibble through jsr _nibble, then the low one falls into it
        pha
        lsr a
        lsr a
        lsr a
        lsr a
        jsr _nibble
        pla
        and #$0f
_nibble
        cmp #10
        bcc +
        sbc #9                  ; carry set: 10-15 -> screen codes 1-6 (a-f)
        jmp put_char
+       ora #$30
        jmp put_char

; Shows a message on the status row (A/Y: its address). Clobbers A, X, Y, ptr, scr.
status
        ; the row cleared from column 0, then the message at column 1
        sta ptr
        sty ptr+1
        ldx #STATUS_ROW
        ldy #0
        jsr locate
        jsr clear_row
        ldx #STATUS_ROW
        ldy #1
        jmp print_at

; Waits A jiffies (1/60 s; the KERNAL's IRQ counts them, so interrupts must be on).
; Waits until the clock's low byte reaches now + A. Clobbers A.
wait_jiffies
        clc
        adc JIFFY_LO
-       cmp JIFFY_LO
        bne -
        rts

; ---------------------------------------------------------------- tables

; the screen rows' addresses, low bytes (25), for locate
row_lo
        .for r = 0, r < 25, r += 1
        .byte <(SCREEN + r * 40)
        .next
; and their high bytes (25)
row_hi
        .for r = 0, r < 25, r += 1
        .byte >(SCREEN + r * 40)
        .next

; the profiles, numbered as the protocol's contract (docs/config-protocol.md: 0-24 the
; 6581s, 25-35 the 8580s, 36-38 the 6581 averages by filter; new ones only appended)
NAMES = 39
; the names' addresses, low bytes (NAMES), by profile number
name_lo
        .byte <p0, <p1, <p2, <p3, <p4, <p5, <p6, <p7, <p8, <p9, <p10, <p11, <p12
        .byte <p13, <p14, <p15, <p16, <p17, <p18, <p19, <p20, <p21, <p22, <p23, <p24
        .byte <p25, <p26, <p27, <p28, <p29, <p30, <p31, <p32, <p33, <p34, <p35
        .byte <p36, <p37, <p38
; and their high bytes (NAMES)
name_hi
        .byte >p0, >p1, >p2, >p3, >p4, >p5, >p6, >p7, >p8, >p9, >p10, >p11, >p12
        .byte >p13, >p14, >p15, >p16, >p17, >p18, >p19, >p20, >p21, >p22, >p23, >p24
        .byte >p25, >p26, >p27, >p28, >p29, >p30, >p31, >p32, >p33, >p34, >p35
        .byte >p36, >p37, >p38
; the names, from column 7 (27 characters leave a space before the class at column 35)
p0      .null "6581 average (22 chips)"
p1      .null "6581 1283 grue"
p2      .null "6581 2383 grue"
p3      .null "6581 3284 grue"
p4      .null "6581 3384 grue"
p5      .null "6581 3484 grue"
p6      .null "6581 0784 Trurl"
p7      .null "6581 1185 grue"
p8      .null "6581 2185 grue"
p9      .null "6581 0586 Rixa"
p10     .null "6581R3 4885 Rixa"
p11     .null "6581R3 4885 grue"
p12     .null "6581R3 0686 grue"
p13     .null "6581R4AR 3488 grue"
p14     .null "6581R4AR 3488 grue (dead)"
p15     .null "6581R4AR 5286 Trurl"
p16     .null "6581R4AR 4486 Trurl"
p17     .null "6581R4AR 3789 Trurl"
p18     .null "6581 4383 Trurl SX-64"
p19     .null "6581 4383 Trurl"
p20     .null "6581R3 4885 Trurl"
p21     .null "6581 3384 Trurl"
p22     .null "6581 3084 Trurl"
p23     .null "6581R3 4785 Trurl"
p24     .null "6581R3 0486S Trurl"
p25     .null "8580 average (10 chips)"
p26     .null "8580 model, reSIDfp samples"
p27     .null "8580R5 5092 grue"
p28     .null "8580R5 3488 grue"
p29     .null "8580R5 0689 Rixa"
p30     .null "8580R5 1489 Trurl"
p31     .null "8580R5 4587 Trurl"
p32     .null "8580R5 3987 Trurl"
p33     .null "8580R5 4388 Trurl"
p34     .null "8580R5 2187 Trurl"
p35     .null "8580R5 3691 Trurl"
p36     .null "6581 dark avg (3 chips)"
p37     .null "6581 medium avg (13 chips)"
p38     .null "6581 light avg (6 chips)"

; the list's order: the 6581s, then the 8580s (picoconf shows the board's model's part);
; per model the averages first, then the single chips, each part from light to dark (the
; low-pass's brightness, firmware/tools/profileclass.py's last line). NAMES entries,
; read by make_rows.
; Hz: 38 1600, 0 591, 37 465, 36 224; 20 2501, 12 2059, 7 1825, 19 1536, 3 1300, 21 976,
; 1 899, 16 674, 24 602, 11 598, 4 518, 9 505, 15 494, 8 491, 2 452, 10 385, 18 372,
; 23 360, 13 345, 17 275, 22 263, 6 238, 14 227, 5 205; the 8580s: 25 1221; 35 1380,
; 31 1332, 34 1293, 32 1255, 30 1252, 27 1193, 26 1193, 33 1169, 28 1163, 29 958.
order
        .byte 38, 0, 37, 36                                     ; the 6581 averages
        .byte 20, 12, 7, 19, 3, 21, 1, 16, 24, 11, 4, 9, 15, 8  ; the 6581s
        .byte 2, 10, 18, 23, 13, 17, 22, 6, 14, 5
; the 8580s' part of `order` (to its end)
order_8580
        .byte 25                                                ; the 8580 average
        .byte 35, 31, 34, 32, 30, 27, 26, 33, 28, 29            ; the 8580s
        .cerror * - order != NAMES, "order: one entry per profile"
ORDER_8580 = order_8580 - order ; the 8580s' part of the list

; each profile's filter class: 0 light, 1 mid, 2 dark (docs/config-protocol.md, Profiles:
; the low-pass's brightness in the full model, firmware/tools/profileclass.py; the 8580s
; against each other). NAMES entries, by profile number.
profile_class
        .byte 1, 1, 1, 0, 1, 2, 2, 0, 1, 1      ; 0-9
        .byte 2, 1, 0, 2, 2, 1, 1, 2, 2, 0      ; 10-19
        .byte 0, 1, 2, 2, 1                     ; 20-24
        .byte 1, 1, 1, 1, 2, 1, 0, 1, 1, 0, 0   ; 25-35
        .byte 2, 1, 0                           ; 36-38
; the classes' names: addresses by class, low bytes then high bytes
class_lo
        .byte <c0, <c1, <c2
class_hi
        .byte >c0, >c1, >c2
c0      .null "light"
c1      .null "mid"
c2      .null "dark"

; the POT modes' names (protocol commands $04/$05), by mode: addresses, low bytes then
; high bytes; the names padded to the same width
mode_lo
        .byte <m0, <m1, <m2, <m3
mode_hi
        .byte >m0, >m1, >m2, >m3
m0      .null "as a SID       "
m1      .null "calibrated     "
m2      .null "Commodore 470k "
m3      .null "Atari 1M       "

; the calibration's prompts, one per step: addresses, low bytes then high bytes
step_lo
        .byte <s0, <s1, <s2, <s3
step_hi
        .byte >s0, >s1, >s2, >s3
s0      .null "Paddle X to its 0 end: SPACE or fire"
s1      .null "Paddle X to its 255 end: SPACE or fire"
s2      .null "Paddle Y to its 0 end: SPACE or fire"
s3      .null "Paddle Y to its 255 end: SPACE or fire"

; the screens' texts and the status messages (screen codes, zero-terminated)
txt_title    .null "picosid configuration"
txt_board    .null "Board: picosid, model "
txt_6581     .null "6581"
txt_8580     .null "8580"
txt_board2   .null ", profile"
txt_defaults .null "Default (+): 6581"
txt_defaults2 .null ", 8580"
txt_no_board .null "No picosid found (commands sent anyway)"
txt_help1    .null "CRSR: move  RETURN: use  M: 6581/8580"
txt_help2    .null "S: save D: defaults P: paddles Q: quit"
txt_paddles  .null "picosid paddles"
txt_ports    .null "Port 1               Port 2"
txt_mode_x   .null "POT X mode: "
txt_mode_y   .null "POT Y mode: "
txt_cal_x    .null "X calibration: "
txt_cal_y    .null "Y calibration: "
txt_min      .null "min $"
txt_max      .null " max $"
txt_trim     .null "Range trim: "
txt_trim2    .null "  (about 2% a step)"
txt_phelp0   .null "+, -: paddle range: up reaches 255 sooner"
txt_phelp1   .null "X, Y: the next mode for that axis"
txt_phelp2   .null "C: calibrate port 1   2: port 2"
txt_phelp3   .null "_: back (S on the main screen saves)"
msg_building .null "Building the profile..."
msg_switched .null "Done."
msg_default  .null "Done: now its model's default (+)."
msg_no_models .null "This firmware has no 6581/8580 defaults."
msg_saved    .null "Saved as the power-on settings."
msg_sure     .null "Back to the defaults? (Y/N)"
msg_defaults .null "Defaults (not saved: S saves)."
msg_empty    .null ""
msg_calibrated .null "Calibrated. S on the main screen saves."

; ---------------------------------------------------------------- variables

; the board, as read_board found it
model         .byte 0           ; '6'/'8' (ASCII), ' ' = no picosid
profile_count .byte 0           ; the profiles the board has (at most NAMES)
active        .byte 0           ; the board's profile
def6581       .byte 0           ; the 6581's default profile (NO_DEFAULT: unknown)
def8580       .byte 0           ; the 8580's
; the main screen's list
cursor        .byte 0           ; the list row under the cursor
list_top      .byte 0           ; the first list row in the window
line          .byte 0           ; draw_list: the window row
shown_row     .byte 0           ; draw_list: the list row on it
shown         .byte 0           ; draw_list: its profile
row_count     .byte 0           ; the list's rows
row_end       .byte 0           ; make_rows: the end of the model's part of `order`
rows          .fill NAMES       ; the list's profiles, in order (make_rows)
; the helpers' own
item          .byte 0           ; show_item: the item asked for
digits        .fill 3           ; print_dec's digits
key_bit       .byte 0           ; key_down's row bit
; the paddle screen (read_pot_settings, read_pots, calibrate)
pot_mode      .byte 0, 0        ; the POT modes, X and Y
pot_x         .word 0           ; the last read (raw: 16-bit)
pot_y         .word 0
pot_trim      .byte 0           ; the paddle range trim (signed, -10..+10)
trim_known    .byte 0           ; 1: the firmware has the trim
trim_delta    .byte 0           ; trim_step: the step (1 or $ff)
raw_mode      .byte 0           ; the raw readout is on
cal_port      .byte 0           ; calibrate: the port select value
cal_index     .byte 0           ; calibrate: the step; also a loop counter
cal_bytes     .fill CAL_BYTES   ; X min, X max, Y min, Y max (low, high)
