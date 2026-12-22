; picoflash: the picosid firmware update from a C64 or C128 (docs/firmware-update.md).
;
; Loads the update in parts, PICOSID.UPD1, PICOSID.UPD2, ... (tools/mkupdate.py --parts: the
; frames, as they're sent, up to 41 KB a part) with the KERNAL's LOAD from the drive
; picoflash was loaded from (so a fast loader speeds it up: JiffyDOS, DolphinDOS, IDE64),
; and sends each part's frames to the board over the SID registers: the frame's kind to
; $D41E, its bytes to $D41D.
; The board answers on $D41D-$D41F: 'U', the frame number's low byte, a status ($A0-$AF).
; OK: the next frame. A CRC error or no answer: the same frame again (MAX_TRIES times at
; most). DONE (the end frame's answer): the image is in the board's flash and checked. Then
; the reboot frame, and the board is identified again. Any other status stops the update;
; the reboot frame then brings the board back with the firmware it had.
;
; Runs at 1 MHz (a C128's 2 MHz mode off): the SID bus is a 1 MHz bus.
;
; Build: 64tass -C -a -o picoflash.prg picoflash.asm
;        64tass -C -a -D NO_BOARD=1 -o picoflash-test.prg picoflash.asm: a test build for
;        VICE (no board there): every frame counts as answered, it says yes by itself and
;        stops in a loop at the end, so a VICE SID dump of the run holds every byte sent
;        (host/fwcheck --dump checks them).
;
; Copyright 2026 Jarkko Lehti. GPL v2 or later.

        .weak
NO_BOARD = 0                    ; -D NO_BOARD=1: the test build
TEST_BASE = $d400               ; and the base it uses (-D TEST_BASE=$d420: set_base's test)
FAKE_CRC = 0                    ; the test build, -D FAKE_CRC=n: data frame n-1 gets two CRC
                                ; errors (its part is loaded again; the dump has it 3
                                ; times). n of 2 or more: with 1 nothing is faked
                                ; (wait_answer)
NO_CONFIRM = 0                  ; -D NO_CONFIRM=1: a test build that never confirms (the
                                ; board must go back to the old firmware within 30 s)
AUTO = 0                        ; -D AUTO=1: unattended (yes by itself, drive 8, back to
                                ; BASIC at the end; more than one board: stops)
        .endweak

; ---------------------------------------------------------------- hardware and KERNAL

CFG_VALUE   = $d41d             ; the protocol's value register; update data (frame bytes)
CFG_COMMAND = $d41e             ; command register; update: a frame's kind starts it
CFG_KEY     = $d41f             ; key register
C128_SPEED  = $d030             ; a C128's VIC: bit 0 = 2 MHz (a C64 reads $FF there)
VIC_BORDER  = $d020
VIC_BG      = $d021
JIFFY_LO    = $a2               ; the KERNAL's jiffy clock, low byte (60 Hz)
DEVICE      = $ba               ; the last device used: the drive picoflash came from

SETLFS      = $ffba
LOAD        = $ffd5             ; A = 0: load; X/Y: the address (secondary address 0)
SETNAM      = $ffbd
CLRCHN      = $ffcc
CHROUT      = $ffd2
GETIN       = $ffe4
PLOT        = $fff0             ; carry clear: the cursor to row X, column Y
LINPRT      = $bdcd             ; BASIC ROM: prints the number A (high) / X (low)

; the configuration protocol (docs/config-protocol.md)
CMD_MUTE     = $09              ; 1: the output fades out
CMD_UPDATE   = $0e              ; with UPDATE_MAGIC: update mode
UPDATE_MAGIC = $55
CMD_CONFIRM  = $0f              ; with CONFIRM_MAGIC: keep the new firmware (on trial)
CONFIRM_MAGIC = $5a
ANSWER_SIGN  = $50              ; 'P' in ASCII: the identify answer's first byte
MODEL_6581   = $36              ; '6', '8' in ASCII: the identify answer's model ($D41E)
MODEL_8580   = $38
ID_SHORT     = 1                ; identify's poll time, in 256 polls (~14 cycles a poll):
ID_LONG      = 16               ; ~4 ms for the scan, ~60 ms while waiting for a reboot
MUTE_WAIT    = 6                ; jiffies between the mute and update mode (the fade: ~4 ms)

; the update protocol (firmware/core/fwupdate.h)
FW_ANSWER    = $55              ; 'U': an update answer's first byte
ST_READY     = $a0              ; the statuses ($A0-$AF)
ST_BUSY      = $a1
ST_OK        = $a2
ST_CRC       = $a3
ST_DONE      = $aa
ST_NOT_TRIAL = $ae              ; confirm: the firmware running isn't on trial (the old one)
ST_LAST      = $af
KIND_HEADER  = $48              ; 'H', 'D', 'E', 'R' in ASCII
KIND_DATA    = $44
KIND_END     = $45
KIND_REBOOT  = $52
REBOOT_CRC   = $40bd            ; the CRC-16 of 'R', number 0, length 0 (mkupdate's CRC)
FRAME_HEAD_LEN = 5              ; a frame's head: kind, number (2), length (2)
FRAME_MAX    = 4096             ; the data in one frame
MAX_TRIES    = 8                ; sends of one frame before giving up
CRC_RELOAD   = 2                ; the CRC error of one frame that has its part loaded again
QUICK_WAIT   = 60               ; jiffies for an answer to come (any, BUSY too: 1 s)
BUSY_WAIT    = 900              ; jiffies for the final answer once BUSY came, counted from
                                ; the start of the wait (15 s: the end's checks)
BACK_TRIES   = 80               ; wait_board: identify tries after the reboot frame,
BACK_GAP     = 15               ; this many jiffies apart

FILE_LFN     = 2                ; the parts' logical file number
FILE_SA      = 0                ; LOAD to PART_BUF (not the file's own address)
LOAD_TRIES   = 3                ; LOADs of one part before giving up
MAX_PARTS    = 9                ; the file name has room for one digit

; A part in memory: "PU", its number (1-), the parts' count, the image's CRC-32 (as in the
; header frame: a part of another update is refused), the frames' length (2 bytes: LOAD's
; end address must agree, so a part cut short is caught), then whole frames. Loaded at
; PART_BUF (the first page after frame_buf); it may reach PART_TOP (the I/O). $A000-$BFFF
; is RAM under the BASIC ROM: read with the ROM banked out. mkupdate.py's PART_MAX must
; stay within PART_TOP - PART_BUF (checked below).
PART_BUF     = (frame_buf + FRAME_MAX + 2 + 255) & $ff00
PART_TOP     = $d000
PART_MAX     = 41 * 1024        ; mkupdate.py --parts: the biggest part, its head included
PART_HEAD    = 10
PART_SIGN0   = $50              ; 'P', 'U' in ASCII
PART_SIGN1   = $55
CPU_PORT     = $01              ; bit 0 clear: the BASIC ROM out (RAM at $A000-$BFFF)

; colours (PETSCII control codes)
WHITE   = 5
GREEN   = 153                   ; light green
RED     = 150                   ; light red
GREY    = 155                   ; light grey
CYAN    = 159
CLEAR   = 147
LOWER   = 14                    ; the upper/lower case character set
RETURN  = 13
KEY_YES = $59                   ; 'Y', 'N' (GETIN's PETSCII, unshifted)
KEY_NO  = $4e

PROGRESS_ROW = 12               ; the "Frame n of m" line, then the bar, then the status
COLUMNS     = 40
SCREEN      = $0400
COLORRAM    = $d800
BAR_LINE    = (PROGRESS_ROW + 1) * 40      ; screen offsets
STATUS_LINE = (PROGRESS_ROW + 2) * 40
BAR_DONE    = $a0               ; screen codes: a reverse space, a dot
BAR_TODO    = $2e
BAR_COLOR   = 13                ; light green

;---------------------------------------------------------------- the board's address

; An access to a configuration register: written for $D41D-$D41F, moved to the chosen
; board's base by set_base (the instruction's operand address goes into the section
; "patches": patch_table).
cfg     .macro
_at     \1 \2
        .section patches
        .word _at + 1
        .send patches
        .endm

SID_AREA     = $d4              ; the scan: pages $D4-$D7 ($D400-$D7FF), a base every
SID_AREA_END = $d8              ; SID_STEP bytes (a SID's registers)
SID_STEP     = $20
VDC_PAGE     = $d6              ; a C128's 80-column chip, also there in C64 mode: not
                                ; probed
MAX_BOARDS   = 8
MIRROR_DELAY = 50               ; find_boards: 5-cycle loops (~250 us) for a write to land

; ---------------------------------------------------------------- zero page

; $B0-$B3 are the tape routines' (unused with a disk). $B2/$B3, the tape buffer pointer,
; isn't set back at the end.
ptr     = $fb                   ; a string or buffer pointer
count   = $fd                   ; a 16-bit byte count (read_frame, copy_src, send_frame);
                                ; set_base's pointer to an operand
probe   = $b0                   ; find_boards: a found board's base (2 bytes)
here    = $b2                   ; and the base it probes (2 bytes)

; ---------------------------------------------------------------- BASIC stub

        * = $0801
        .word basic_end, 10     ; 10 SYS 2061: the link to the next line, the line number,
        .byte $9e               ; the SYS token,
        .text "2061"            ; start's address in decimal ($080D),
        .byte 0                 ; the line's end
basic_end
        .word 0                 ; no next line: the program's end

; ---------------------------------------------------------------- start

; Finds the board, loads the update's first part and shows what's in it, asks, then sends
; it. Entered by SYS from BASIC; returns there (rts) in the unattended build.
start
        ; a C128 (C64 mode): 1 MHz, only bit 0 cleared (a C64 reads $FF there: left alone)
        lda C128_SPEED
        cmp #$ff
        beq +
        and #$fe
        sta C128_SPEED
+       lda #0                  ; a black screen, and the title
        sta VIC_BORDER
        sta VIC_BG
        lda #<t_title
        ldy #>t_title
        jsr print
        ; the drive: the one picoflash was loaded from (8 if that isn't a drive)
        lda DEVICE
        cmp #8
        bcs +
        lda #8
        sta DEVICE
+
.if AUTO
        lda #8                  ; unattended: drive 8 (started by DMA, DEVICE says nothing)
        sta DEVICE
.endif
        ; step 1: the board(s): none found, the message and out; else the one to update
        ; (choose_board sets the base every register access uses from here on)
.if !NO_BOARD
        jsr find_boards
        lda board_count
        bne +
        lda #<t_no_board
        ldy #>t_no_board
        jsr print
        jmp exit_key
+       jsr choose_board
.else
        lda #<TEST_BASE         ; the test build: no scan
        sta base_lo
        lda #>TEST_BASE
        sta base_hi
        jsr set_base
.endif

        ; step 2: the update's first part (read_frame loads it), its first frame: the header
        jsr read_frame
        bcs _no_file
        lda frame_head
        cmp #KIND_HEADER
        bne _no_file
        ; the header's magic "PSFW" (bytes 0-3), and its image CRC (12-15) the same as
        ; part 1's head says
        ldx #3
-       lda frame_buf,x
        cmp magic,x
        bne _no_file
        lda frame_buf+12,x
        cmp image_crc,x
        bne _no_file
        dex
        bpl -
        jsr show_header
        jmp ask
_no_file
        ; no part 1, or not an update (the part's head or the header frame wrong)
        lda #<t_no_file
        ldy #>t_no_file
        jsr print
        jmp close_exit

; Asks Y/N: Y goes on to the update, N back to BASIC (after a key). Other keys are ignored.
ask
        lda #<t_ask
        ldy #>t_ask
        jsr print
.if NO_BOARD || AUTO
        jmp update              ; the test build, unattended: yes (no keys)
.endif
-       jsr GETIN               ; (0: no key yet)
        cmp #KEY_YES
        beq update
        cmp #KEY_NO
        bne -
        jmp close_exit

; The update: the sound off, update mode, then every frame of the file.
update
        lda #<t_starting
        ldy #>t_starting
        jsr print
        lda #CMD_MUTE           ; the output fades out (~4 ms), then update mode
        ldx #1
        jsr send_command
        ldx #MUTE_WAIT
        jsr wait_jiffies
        lda #CMD_UPDATE
        ldx #UPDATE_MAGIC
        jsr send_command
        lda #0                  ; the answer: frame 0, READY
        sta want
        jsr wait_answer
        bcs _no_mode
        cmp #ST_READY
        bne _refused
        lda #1                  ; the progress area from here on
        sta showing
        jsr show_progress
        jmp send_loop
_refused
        ; update mode is on, but the board won't write (no slots, or on trial): its reason,
        ; then the reboot frame brings the sound back
        jsr print_status
        jsr send_reboot
        jmp close_exit
_no_mode
        lda #CMD_MUTE           ; the sound back on (the board stays as it was)
        ldx #0
        jsr send_command
        lda #<t_no_mode
        ldy #>t_no_mode
        jsr print
        jmp close_exit

; Sends the frame in the buffer until it's taken, then reads the next one. Entered with the
; header frame read (by start); ends in done or failed.
send_loop
        lda #0                  ; a new frame: its sends and CRC errors from 0
        sta tries
        sta crc_fails
_send
        ; the frame out ("Sending"), then its answer awaited ("The board writes")
        lda #<t_st_send
        ldy #>t_st_send
        jsr set_status
        jsr send_frame
        lda #<t_st_board
        ldy #>t_st_board
        jsr set_status
        lda frame_head+1        ; the answer carries the number's low byte
        sta want
        jsr wait_answer
        bcs _retry              ; no answer: the frame again
        cmp #ST_OK
        beq _next
        cmp #ST_DONE
        beq done
        cmp #ST_CRC
        beq _crc
        ; any other status: the update stops. "The board answered $xx", then the status's
        ; name (the status kept on the stack: below and print clobber A)
        pha
        jsr below
        lda #<t_answer
        ldy #>t_answer
        jsr print
        pla
        pha
        jsr print_hex
        pla
        jsr print_status
        jmp failed
_crc
        ; a CRC error twice: the frame in memory may be wrong (a bad read): its part again
        ; from the disk, and the frame from that. (Only at the second: a frame gets one
        ; reload, then its other sends count toward MAX_TRIES as usual.)
        inc crc_fails
        lda crc_fails
        cmp #CRC_RELOAD
        bne _retry
        jsr reload_frame
        bcs _read_error
_retry
        ; the frame again (counted for the progress line), up to MAX_TRIES sends in all
        inc retries
        inc tries
        lda tries
        cmp #MAX_TRIES
        bcc _send
        jsr below
        lda #<t_gave_up
        ldy #>t_gave_up
        jsr print
        jmp failed
_next
        ; taken: the progress line counts it, then the next frame (the next part loaded
        ; when this one is used up)
        jsr show_progress
        jsr read_frame
        bcs _read_error
        jmp send_loop
_read_error
        ; no next frame though the end hasn't come: a part missing, unreadable, broken or
        ; from another update
        jsr below
        lda #<t_read_error
        ldy #>t_read_error
        jsr print
        jmp failed

; DONE: the image is in the flash, checked. The board reboots (the reboot frame), then it's
; identified again.
done
        ; the bar full (the end frame's number: every data frame), "Done" and the message
        jsr show_progress
        lda #<t_st_done
        ldy #>t_st_done
        jsr set_status
        jsr below
        lda #<t_done
        ldy #>t_done
        jsr print
        ; the reboot frame: the board starts the new image on trial; then wait for it
        jsr close_file
        jsr send_reboot
        lda #<t_rebooting
        ldy #>t_rebooting
        jsr print
        jsr wait_board
.if !NO_CONFIRM
        ; back: the confirm. Not back: none (it goes back to the old one by itself).
        bcs +
        jsr confirm
+
.endif
        jmp exit_key

; The update stopped: the board reboots with the firmware it has. (The cursor is under the
; progress area already, after the reason.)
failed
        jsr close_file
        jsr send_reboot
        lda #<t_failed
        ldy #>t_failed
        jsr print
        jsr wait_board
        jmp exit_key

; The update didn't start (no file, N, update mode refused or not there): the KERNAL's
; channels back, then exit_key.
close_exit
        jsr close_file
        ; (falls through)

; Waits for a key, then back to BASIC: the rts returns from start (to SYS). The stack
; holds only that return address here: every way in is a jmp from start's own level.
exit_key
.if NO_BOARD
        jmp *                   ; the test build: stays here until VICE stops
.endif
.if AUTO
        rts                     ; unattended: back to BASIC
.endif
        lda #<t_key
        ldy #>t_key
        jsr print
-       jsr GETIN
        beq -
        rts

; ---------------------------------------------------------------- finding the board

; Finds the picosids in $D400-$D7FF, 32 bytes apart (on a C128 not $D600-$D6FF). A single
; board answers at every mirror of its address, so a base where the answer goes away when a
; board found already is written to is that board again, and is left out.
; Stops at MAX_BOARDS. Every probe goes through set_base, so the base is left at the last
; one probed (choose_board sets the chosen one).
; Out: board_count, boards_lo/hi (the bases), boards_model ('6'/'8'). Clobbers A, X, Y,
; ptr, count.
find_boards
        lda #<t_searching
        ldy #>t_searching
        jsr print
        lda #0                  ; none found yet; the first base: $D400
        sta board_count
        sta here
        lda #SID_AREA
        sta here+1
_base
        lda here+1              ; a C128: not its 80-column chip's page
        cmp #VDC_PAGE
        bne +
        lda C128_SPEED          ; $FF on a C64 (no register there)
        cmp #$ff
        bne _next
+       ; identify at this base: every configuration register access moved here first
        lda here
        sta base_lo
        lda here+1
        sta base_hi
        jsr set_base
        ldy #ID_SHORT           ; a short wait: the answer takes ~30 us (256 polls: ~4 ms)
        jsr identify
        bcs _next
        sta found_model
        ; the same board as one found already? A write there hides the answer here.
        ; X: the found board tried, probe: its base, Y: the value register's offset in
        ; both (probe),y and (here),y
        ldx #0
_mirror
        cpx board_count
        beq _new
        lda boards_lo,x
        sta probe
        lda boards_hi,x
        sta probe+1
        ldy #CFG_VALUE & $1f
        lda #0
        sta (probe),y           ; (a $00 to $1D: not a command, hides an answer)
        txa                     ; the board takes the write in a few us: ~250 us
        pha
        ldx #MIRROR_DELAY
-       dex
        bne -
        pla
        tax
        lda (here),y
        cmp #ANSWER_SIGN
        bne _next               ; gone: a mirror
        inx
        bne _mirror             ; (always: X is at most MAX_BOARDS)
_new
        ; a new board: its base and model in the lists
        ldx board_count
        lda here
        sta boards_lo,x
        lda here+1
        sta boards_hi,x
        lda found_model
        sta boards_model,x
        inx
        stx board_count
        cpx #MAX_BOARDS
        beq _done
_next
        lda here                ; the next base, 32 bytes on (16 bits), until $D800
        clc
        adc #SID_STEP
        sta here
        bcc _base
        inc here+1
        lda here+1
        cmp #SID_AREA_END
        bne _base
_done
        rts

; Shows the boards found; with more than one, asks which to update (1-n). Sets the base.
; In: board_count (1 or more), the lists find_boards filled. Out: chosen, base_lo/hi, the
; accesses patched. Clobbers A, X, Y, ptr, count.
choose_board
        lda #0
        sta chosen
        lda board_count
        cmp #2
        bcs _list
        ; one board: "picosid found at $D400 (6581 mode)", and it's the one
        lda #<t_board_at
        ldy #>t_board_at
        jsr print
        ldx #0
        jsr print_board
        jmp _use
_list
        ; more: a line each, "1: $D400 (6581 mode)" (chosen holds the loop's counter:
        ; print_board clobbers X)
        lda #<t_boards
        ldy #>t_boards
        jsr print
        ldx #0
-       stx chosen
        txa
        clc
        adc #$31                ; '1'
        jsr CHROUT
        lda #$3a                ; ':'
        jsr CHROUT
        lda #$20                ; a space
        jsr CHROUT
        ldx chosen
        jsr print_board
        ldx chosen
        inx
        cpx board_count
        bne -
.if AUTO
        pla                     ; unattended: no one to choose; back to BASIC (start's
        pla                     ; jsr here dropped: the rts returns from start)
        rts
.endif
        ; the key 1-n: '1' and up minus '1' is the board's index. Below '1' (GETIN's 0
        ; when no key, too) the subtraction borrows (carry clear): ignored, as is a number
        ; past the last board.
        lda #<t_which
        ldy #>t_which
        jsr print
-       jsr GETIN
        sec
        sbc #$31                ; '1'
        bcc -
        cmp board_count
        bcs -
        sta chosen
_use
        ; the chosen board's base, and every access moved there
        ldx chosen
        lda boards_lo,x
        sta base_lo
        lda boards_hi,x
        sta base_hi
        jmp set_base

; Prints board X (an index into the lists): "$D400 (6581 mode)" and a RETURN.
; Clobbers A, X, Y, ptr.
print_board
        stx board_x             ; (print_hex clobbers X)
        lda #$24                ; '$', then the base in hex
        jsr CHROUT
        ldx board_x
        lda boards_hi,x
        jsr print_hex
        ldx board_x
        lda boards_lo,x
        jsr print_hex
        ; " (", then the model
        lda #<t_model_open
        ldy #>t_model_open
        jsr print
        ldx board_x
        lda boards_model,x
        cmp #MODEL_8580
        beq +
        lda #<t_6581
        ldy #>t_6581
        jmp print
+       lda #<t_8580
        ldy #>t_8580
        jmp print

; Moves every configuration register access (patch_table) to the base base_hi/base_lo
; (32-byte aligned): the operand keeps its register ($1D-$1F). Self-modifying: it rewrites
; the operands of the instructions the cfg macro made.
; Clobbers A, Y, ptr, count.
set_base
        lda #<patch_table
        sta ptr
        lda #>patch_table
        sta ptr+1
_site
        ; ptr: the next table entry, until patch_end (16-bit compare)
        lda ptr
        cmp #<patch_end
        bne +
        lda ptr+1
        cmp #>patch_end
        beq _done
+       ldy #0                  ; the operand's address
        lda (ptr),y
        sta count
        iny
        lda (ptr),y
        sta count+1
        dey                     ; its low byte: the register, on the new base
        lda (count),y
        and #$1f
        ora base_lo
        sta (count),y
        iny                     ; its high byte: the base's page
        lda base_hi
        sta (count),y
        lda ptr                 ; the next entry, 2 bytes on
        clc
        adc #2
        sta ptr
        bcc _site
        inc ptr+1
        bne _site               ; (always: the table isn't at $FFxx)
_done
        rts

; ---------------------------------------------------------------- the update file

; Nothing to close (LOAD closes the file itself); the KERNAL's channels back to the screen.
; Clobbers A, X.
close_file
        jmp CLRCHN

; Loads the next part (part_no + 1) to PART_BUF and checks its head: the sign, its number,
; the parts' count and the image's CRC (part 1's are kept, the others must match them).
; Out: carry clear (src: its first frame, part_end: its end), or carry set: not loaded, too
; big, or another update's part. Clobbers A, X, Y, ptr (and part_no stays counted up on a
; failure).
load_part
        inc part_no
        lda part_no             ; the name's last character: the number (1-9)
        cmp #MAX_PARTS + 1
        bcc +
        jmp _fail               ; (out of a branch's reach)
+       ora #$30                ; 1-9 to the digit '1'-'9'
        sta file_name_end - 1
        lda showing             ; once the progress area is up: the status line
        beq +
        lda #<t_st_read
        ldy #>t_st_read
        jsr set_status
+       lda #LOAD_TRIES
        sta load_tries
_try
        ; the file: from the drive picoflash came from, secondary address 0 (LOAD to the
        ; address in X/Y, not the file's own)
        lda #FILE_LFN
        ldx DEVICE
        ldy #FILE_SA
        jsr SETLFS
        lda #file_name_end - file_name
        ldx #<file_name
        ldy #>file_name
        jsr SETNAM
        ; a LOAD that fails (carry set) is tried again: a fast loader's transfer can break
        ; off (DolphinDOS on the U64 did, with the U64's memory read over the network
        ; halting the C64 now and then: status $42, a timeout)
        lda #0                  ; load (not verify), to X/Y
        ldx #<PART_BUF
        ldy #>PART_BUF
        jsr LOAD
        bcc _loaded
        dec load_tries
        bne _try
        jmp _fail
_loaded
        stx load_end            ; X/Y: the end + 1
        sty load_end+1
        ; the end: after the head, the frames' length from it (not past PART_TOP). The
        ; carry out of the high byte: past $FFFF.
        lda PART_BUF+8
        clc
        adc #<(PART_BUF + PART_HEAD)
        sta part_end
        lda PART_BUF+9
        adc #>(PART_BUF + PART_HEAD)
        sta part_end+1
        bcs _fail
        cmp #>PART_TOP
        bcc +
        bne _fail
        lda part_end
        bne _fail               ; (PART_TOP is on a page)
+       ; and LOAD's end the same (a part cut short or too long: not this update's)
        lda part_end
        cmp load_end
        bne _fail
        lda part_end+1
        cmp load_end+1
        bne _fail
        ; the head (below $A000: no banking): "PU", then the part's number
        lda PART_BUF
        cmp #PART_SIGN0
        bne _fail
        lda PART_BUF+1
        cmp #PART_SIGN1
        bne _fail
        lda PART_BUF+2
        cmp part_no
        bne _fail
        lda part_no
        cmp #1
        bne _match
        lda PART_BUF+3          ; part 1: the count and the CRC are kept
        sta part_count
        ldx #3
-       lda PART_BUF+4,x
        sta image_crc,x
        dex
        bpl -
        bmi _ok                 ; (always: X is $FF here)
_match
        ; a later part: the count and the CRC must be part 1's
        lda PART_BUF+3
        cmp part_count
        bne _fail
        ldx #3
-       lda PART_BUF+4,x
        cmp image_crc,x
        bne _fail
        dex
        bpl -
_ok
        ; src: the first frame, after the head
        lda #<(PART_BUF + PART_HEAD)
        sta src
        lda #>(PART_BUF + PART_HEAD)
        sta src+1
        clc
        rts
_fail
        sec
        rts

; Reads the next frame from the parts (the next part loaded when this one is used up): its
; kind, number and length into frame_head, its data and CRC (length + 2 bytes) into
; frame_buf. A frame never crosses a part's end.
; Out: carry clear, or carry set: no part (or the last one used up), a length over
; FRAME_MAX, or a frame past its part's end. Clobbers A, X, Y, ptr, count.
read_frame
        ; this part used up (or none yet: src and part_end both start at 0): the next one
        lda src
        cmp part_end
        bne _have
        lda src+1
        cmp part_end+1
        bne _have
        lda part_no
        beq +                   ; none loaded yet
        cmp part_count
        bcs _fail               ; the last one: no more frames
+       jsr load_part
        bcs _fail
_have
        lda src                 ; where this frame starts (reload_frame)
        sta frame_src
        lda src+1
        sta frame_src+1
        ; the five head bytes (kind, number, length) to frame_head; src moves past them
        lda #<frame_head
        sta ptr
        lda #>frame_head
        sta ptr+1
        lda #FRAME_HEAD_LEN
        sta count
        lda #0
        sta count+1
        jsr copy_src
        ; the length: FRAME_MAX at most (FRAME_MAX is on a page: its low byte 0)
        lda frame_head+4
        cmp #>FRAME_MAX
        bcc _length_ok
        bne _fail
        lda frame_head+3
        bne _fail
_length_ok
        ; the data and the CRC (count = length + 2 bytes): inside the part?
        lda frame_head+3
        clc
        adc #2
        sta count
        lda frame_head+4
        adc #0
        sta count+1
        lda src                 ; src + count, the low byte in X
        clc
        adc count
        tax
        lda src+1
        adc count+1
        cmp part_end+1          ; src + count <= part_end
        bcc _inside
        bne _fail
        cpx part_end
        beq _inside
        bcs _fail               ; (lower: on to _inside)
_inside
        ; the data and the CRC to frame_buf (count is still length + 2)
        lda #<frame_buf
        sta ptr
        lda #>frame_buf
        sta ptr+1
        jsr copy_src
        clc
        rts
_fail
        sec
        rts

; Loads the part of the frame in frame_buf again and reads that frame from it once more
; (a frame the board found a CRC error in twice: the copy in memory may be wrong).
; Out: carry clear, or carry set: the part not loaded again. Clobbers A, X, Y, ptr, count.
reload_frame
        dec part_no             ; load_part loads part_no + 1
        jsr load_part
        bcs _fail
        lda frame_src           ; back to the frame's start in the fresh copy
        sta src
        lda frame_src+1
        sta src+1
        jsr read_frame
        php                     ; (read_frame's carry kept over set_status)
        lda #<t_st_send         ; (load_part showed the loading)
        ldy #>t_st_send
        jsr set_status
        plp
        rts
_fail
        rts                     ; (carry set)

; Copies count bytes (16 bits, 1 or more) from src to (ptr), with the BASIC ROM banked out
; (the parts reach under it); src moves on, ptr and count end used up. Interrupts stay on:
; the KERNAL's interrupt doesn't need BASIC. Clobbers A, Y.
copy_src
        ; src isn't in the zero page: it becomes the operand of the LDA at _read
        ; (self-modified), which then counts up as the source pointer
        lda src
        sta _read+1
        lda src+1
        sta _read+2
        ; $01 bit 0 cleared: BASIC ROM out, RAM at $A000-$BFFF (KERNAL and I/O stay in);
        ; the old value kept on the stack
        lda CPU_PORT
        pha
        and #$fe
        sta CPU_PORT
        ldy #0                  ; (Y stays 0: ptr itself moves)
_read
        lda $ffff               ; (the operand: the source byte)
        sta (ptr),y
        inc _read+1             ; the source on (16 bits, in the operand)
        bne +
        inc _read+2
+       inc ptr
        bne +
        inc ptr+1
+       lda count               ; count down (16 bits)
        bne +
        dec count+1
+       dec count
        lda count
        ora count+1
        bne _read
        pla                     ; the banking as it was
        sta CPU_PORT
        lda _read+1             ; src: past the bytes copied
        sta src
        lda _read+2
        sta src+1
        rts

; Shows the header frame's version, the image's size and the frames; keeps the data frames'
; count in total. In: the header frame in frame_buf. Clobbers A, X, Y, ptr.
; (the header: magic 0-3, format 4, frames 6-7, length 8-11, CRC 12-15, version 16-31)
show_header
        ; the version text: mkupdate.py writes 15 characters at most, zero-padded
        lda #<t_version
        ldy #>t_version
        jsr print
        lda #<(frame_buf + 16)
        sta ptr
        lda #>(frame_buf + 16)
        sta ptr+1
        ldy #15
        jsr print_ascii
        lda #<t_size
        ldy #>t_size
        jsr print
        ; the length in KB (rounded down): bits 10-23 (byte 11 isn't read: an image under
        ; 16 MB). Low byte: byte 9's top 6 bits and byte 10's low 2; high: byte 10's top 6.
        lda frame_buf+9
        lsr a
        lsr a
        sta kbytes
        lda frame_buf+10
        asl a
        asl a
        asl a
        asl a
        asl a
        asl a
        ora kbytes
        tax
        lda frame_buf+10
        lsr a
        lsr a
        jsr LINPRT              ; A (high) / X (low)
        lda #<t_kb
        ldy #>t_kb
        jsr print
        lda frame_buf+6         ; the data frames, for the progress line
        sta total
        lda frame_buf+7         ; (A: the high byte for LINPRT)
        sta total+1
        ldx total
        jsr LINPRT
        lda #<t_frames
        ldy #>t_frames
        jmp print

; ---------------------------------------------------------------- sending

; Sends the frame in frame_head/frame_buf: the kind to $D41E (a frame starts), the number,
; the length, the data and the CRC to $D41D. Clobbers A, X, Y, ptr, count.
send_frame
        ; the kind starts the frame, then the head's other four bytes (number, length)
        lda frame_head
        #cfg sta, CFG_COMMAND
        ldx #1
-       lda frame_head,x
        #cfg sta, CFG_VALUE
        inx
        cpx #FRAME_HEAD_LEN
        bne -
        lda frame_head+3        ; count = length + 2 (the CRC)
        clc
        adc #2
        sta count
        lda frame_head+4
        adc #0
        sta count+1
        lda #<frame_buf         ; (on a page: (ptr),y never crosses one)
        sta ptr
        lda #>frame_buf
        sta ptr+1
        ldy #0
        ldx count+1             ; the whole pages first
        beq _part
_page
        lda (ptr),y             ; 14 cycles a byte: core 0 takes them at once
        #cfg sta, CFG_VALUE
        iny
        bne _page
        inc ptr+1
        dex
        bne _page
_part
        ldx count               ; then the rest (Y is 0 again after whole pages)
        beq _done
-       lda (ptr),y
        #cfg sta, CFG_VALUE
        iny
        dex
        bne -
_done
        rts

; Sends the reboot frame ('R', number 0, no data). It's built in frame_head/frame_buf (the
; frame there is lost), its CRC precomputed. No answer is waited for. Clobbers A, X, Y, ptr,
; count.
send_reboot
        lda #KIND_REBOOT        ; the head: 'R', number 0, length 0
        sta frame_head
        lda #0
        sta frame_head+1
        sta frame_head+2
        sta frame_head+3
        sta frame_head+4
        lda #<REBOOT_CRC        ; the CRC (low byte first): the only bytes after the head
        sta frame_buf
        lda #>REBOOT_CRC
        sta frame_buf+1
        jmp send_frame

; Waits for the board's answer to frame number want (its low byte): 'U', want, a status.
; No answer within QUICK_WAIT jiffies, or none but BUSY within BUSY_WAIT (both counted from
; the call): carry set.
; In: want. Out: carry clear, A = the status (not BUSY). Clobbers X.
wait_answer
.if NO_BOARD
        ; the test build: READY for update mode, DONE for the end, else OK. want 0 is
        ; update mode's answer the first time (sent_any still 0), then frame 0 (the header,
        ; or a data frame whose number's low byte is 0).
        lda want
        bne _numbered
        lda frame_head
        cmp #KIND_END
        beq _end
        lda #ST_OK
        ldx sent_any
        bne _out
        inc sent_any
        lda #ST_READY
        bne _out                ; (always: the status is never 0)
_end    lda #ST_DONE
        bne _out
_numbered
        lda frame_head
        cmp #KIND_END
        beq _end
.if FAKE_CRC
        ; FAKE_CRC n: data frame n-1 is answered CRC twice (fake_left counts them down).
        ; n >= 2: data frame 0 (want 0) takes the path above, which never fakes.
        cmp #KIND_DATA
        bne _good
        lda want
        cmp #<(FAKE_CRC - 1)
        bne _good
        lda fake_left
        beq _good
        dec fake_left
        lda #ST_CRC
        bne _out
_good
.endif
        lda #ST_OK
_out    clc
        rts
.if FAKE_CRC
fake_left .byte 2               ; the CRC answers still to give
.endif
.else
        ; the limit: QUICK_WAIT jiffies from now (BUSY raises it); waited counts them
        lda #<QUICK_WAIT
        sta limit
        lda #>QUICK_WAIT
        sta limit+1
        lda #0
        sta waited
        sta waited+1
        lda JIFFY_LO
        sta last_jiffy
_poll
        ; an answer: 'U' on $D41D, want on $D41E, a status $A0-$AF on $D41F. A stale bus
        ; value reads the same in all three, so it can't pass ('U' isn't a status).
        #cfg lda, CFG_VALUE
        cmp #FW_ANSWER
        bne _tick
        #cfg lda, CFG_COMMAND
        cmp want
        bne _tick
        #cfg lda, CFG_KEY
        cmp #ST_READY
        bcc _tick
        cmp #ST_LAST + 1
        bcs _tick
        cmp #ST_BUSY
        bne _answer
        ; BUSY: the board works on it: the longer wait (waited isn't reset: BUSY_WAIT
        ; counts from the call too)
        lda #<BUSY_WAIT
        sta limit
        lda #>BUSY_WAIT
        sta limit+1
_tick
        ; one more jiffy waited? Then the limit (16 bits)
        lda JIFFY_LO
        cmp last_jiffy
        beq _poll
        sta last_jiffy
        inc waited
        bne +
        inc waited+1
+       lda waited+1            ; waited >= limit: out
        cmp limit+1
        bcc _poll
        bne _timeout
        lda waited
        cmp limit
        bcc _poll
_timeout
        sec
        rts
_answer
        clc
        rts
.endif

; --------------------------------------------------------------- the configuration protocol

; Writes the key "grue" (ASCII) to $D41F: the next command and value run.
; Clobbers A, X.
send_key
        ldx #0
-       lda key_bytes,x
        #cfg sta, CFG_KEY
        inx
        cpx #key_end - key_bytes
        bne -
        rts
key_bytes                       ; the key, "grue" in ASCII (docs/config-protocol.md)
        .byte $67, $72, $75, $65
key_end

; Sends a command: the key, the command, the value.
; A: command, X: value. Clobbers A, X, Y.
send_command
        tay                     ; the command in Y, the value on the stack (send_key
        txa                     ; clobbers A and X)
        pha
        jsr send_key
        #cfg sty, CFG_COMMAND
        pla
        #cfg sta, CFG_VALUE     ; the command runs now
        rts

; Identify: "PICOSID" (ASCII) to $D41D, then polls $D41D/$D41E for 'P' and '6'/'8' (the
; answer comes within ~30 us; a real SID reads the bus value, 'D', on all three).
; Y: how long to poll, in 256s (a poll that misses: ~14 cycles; 16: ~60 ms).
; Out: carry clear and A = '6'/'8' (ASCII), or carry set: no picosid. Clobbers X, Y.
identify
        sty id_wait
        ldx #0                  ; the seven bytes, no key needed
-       lda id_string,x
        #cfg sta, CFG_VALUE
        inx
        cpx #id_end - id_string
        bne -
        ldx #0                  ; up to id_wait x 256 polls (X from 0: 256 the first time)
        ldy id_wait
_poll
        #cfg lda, CFG_VALUE
        cmp #ANSWER_SIGN
        bne _again
        #cfg lda, CFG_COMMAND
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
; identify's string, written to $D41D (upper case: the same bytes in ASCII and PETSCII)
id_string
        .byte $50, $49, $43, $4f, $53, $49, $44     ; "PICOSID" in ASCII
id_end

; After the reboot frame: up to ~24 s for the board to answer identify again (it builds its
; profile first): BACK_TRIES tries, BACK_GAP jiffies apart (20 s), and each try's polls
; (~60 ms). The trial lasts 30 s from the restart. Prints what it found.
; Out: carry clear: it's back. Clobbers A, X, Y, ptr; tries (its count of tries).
wait_board
.if NO_BOARD
        sec                     ; the test build: no board to come back (no confirm)
        rts
.else
        lda #BACK_TRIES
        sta tries
-       ldx #BACK_GAP
        jsr wait_jiffies
        ldy #ID_LONG
        jsr identify
        bcc _back
        dec tries
        bne -
        ; not back: the board goes back to the firmware it had by itself
        lda #<t_not_back
        ldy #>t_not_back
        jsr print
        sec
        rts
_back
        lda #<t_back
        ldy #>t_back
        jsr print
        clc
        rts
.endif

; After an update: the board restarted into the new firmware on trial (the boot ROM's try
; before you buy). The confirm command keeps it; without it the board goes back to the
; firmware it had, 30 s after the restart. Prints the outcome. Clobbers A, X, Y, ptr.
confirm
        lda #CMD_CONFIRM
        ldx #CONFIRM_MAGIC
        jsr send_command
        lda #CMD_CONFIRM        ; the answer: 'U', $0F, the status
        sta want
        jsr wait_answer
        bcs _no_answer
        ; DONE: it stays; not on trial: the old firmware runs (the new one didn't start);
        ; anything else (a flash error in the buy, no slots): its name
        cmp #ST_DONE
        beq _kept
        cmp #ST_NOT_TRIAL
        beq _old
        jmp print_status
_kept
        lda #<t_kept
        ldy #>t_kept
        jmp print
_old
        lda #<t_old
        ldy #>t_old
        jmp print
_no_answer
        lda #<t_no_confirm
        ldy #>t_no_confirm
        jmp print

; ---------------------------------------------------------------- screen

; Prints the zero-terminated PETSCII string at A (low) / Y (high), 256 characters at most.
; Clobbers A, Y, ptr.
print
        sta ptr
        sty ptr+1
        ldy #0
-       lda (ptr),y             ; (CHROUT keeps Y)
        beq +
        jsr CHROUT
        iny
        bne -
+       rts

; Prints up to Y ASCII characters from ptr (a zero ends it early), in PETSCII for the
; upper/lower case set: a-z down to $41-$5A, A-Z up to $C1-$DA; the rest as it is.
; In: ptr, Y (1 or more). Clobbers A, X, Y.
print_ascii
        sty ascii_left          ; (the count, as Y indexes)
        ldy #0
-       lda (ptr),y
        beq _end
        cmp #$61                ; a-z
        bcc +
        cmp #$7b
        bcs +
        and #$df
        bne _out                ; (always: $41-$5A)
+       cmp #$41                ; A-Z
        bcc _out
        cmp #$5b
        bcs _out
        ora #$80
_out    jsr CHROUT
        iny
        cpy ascii_left
        bne -
_end    rts

; The progress area: "Frame n of m, sent again: r" (n: the data frames taken; the header:
; 0, the end: all), and the bar under it (n / m of 40 columns). In: frame_head (the frame
; just taken), total, retries. Clobbers A, X, Y, ptr.
show_progress
        ldx #PROGRESS_ROW       ; the cursor to the line's start
        ldy #0
        clc
        jsr PLOT
        lda #<t_frame
        ldy #>t_frame
        jsr print
        ldx frame_head+1        ; the header's number is 0, the end's the data frames'
        lda frame_head+2
        ldy frame_head
        cpy #KIND_DATA          ; a data frame: its number + 1 (they count from 0)
        bne +
        inx                     ; (16 bits: the high byte up when X wraps)
        bne +
        clc
        adc #1
+       stx frames_done
        sta frames_done+1
        jsr LINPRT
        ; " of m, sent again: r", then three spaces (over what the row held before)
        lda #<t_of
        ldy #>t_of
        jsr print
        lda total+1
        ldx total
        jsr LINPRT
        lda #<t_retries
        ldy #>t_retries
        jsr print
        lda #0
        ldx retries
        jsr LINPRT
        lda #<t_spaces
        ldy #>t_spaces
        jsr print
        ; the bar: column c is done when done * 40 >= (c + 1) * total (no division; 16
        ; bits are enough up to 1638 frames)
        lda frames_done         ; scaled = done * 40 = done * 32 + done * 8
        sta scaled
        lda frames_done+1
        sta scaled+1
        ldx #3
-       asl scaled
        rol scaled+1
        dex
        bne -
        lda scaled              ; done * 8
        sta step
        lda scaled+1
        sta step+1
        asl scaled
        rol scaled+1
        asl scaled
        rol scaled+1            ; done * 32
        lda scaled              ; + done * 8: done * 40
        clc
        adc step
        sta scaled
        lda scaled+1
        adc step+1
        sta scaled+1
        lda total               ; step = (c + 1) * total, from c = 0
        sta step
        lda total+1
        sta step+1
        ldx #0                  ; X: the column
_column
        lda #BAR_TODO
        ldy scaled+1            ; scaled >= step: done
        cpy step+1
        bcc _put
        bne _done_col
        ldy scaled
        cpy step
        bcc _put
_done_col
        lda #BAR_DONE
_put
        ; the column's character and colour straight to the screen (no CHROUT, no cursor),
        ; then step on by total for the next column
        sta SCREEN + BAR_LINE,x
        lda #BAR_COLOR
        sta COLORRAM + BAR_LINE,x
        lda step
        clc
        adc total
        sta step
        lda step+1
        adc total+1
        sta step+1
        inx
        cpx #COLUMNS
        bne _column
        rts

; The status line: cleared, then the text at A (low) / Y (high). Clobbers A, X, Y, ptr.
set_status
        pha                     ; the text's address kept over the clearing and PLOT
        tya
        pha
        ldx #COLUMNS - 1        ; the row cleared straight in the screen memory
        lda #$20                ; a space (screen code)
-       sta SCREEN + STATUS_LINE,x
        dex
        bpl -
        ldx #PROGRESS_ROW + 2   ; the cursor to its start, and the text
        ldy #0
        clc
        jsr PLOT
        pla
        tay
        pla
        jmp print

; The cursor under the progress area, for the messages that follow. Clobbers A, X, Y.
below
        ldx #PROGRESS_ROW + 4
        ldy #0
        clc
        jmp PLOT

; Prints the status in A as its name. Clobbers A, X, Y, ptr.
print_status
        sec                     ; the index: status - $A0 (below $A0 wraps to $60 and up)
        sbc #ST_READY
        cmp #status_count
        bcc +
        lda #status_count       ; out of the table: "Unknown answer." (the entry after it)
+       asl a                   ; 2 bytes an entry
        tax
        lda status_texts,x      ; the address to A (low) / Y (high) for print
        pha
        lda status_texts+1,x
        tay
        pla
        jmp print

; Prints A as two hex digits (A-F upper case in the upper/lower case set). Clobbers A, X.
print_hex
        pha                     ; the high nibble first
        lsr a
        lsr a
        lsr a
        lsr a
        jsr _digit
        pla                     ; then the low one: falls into _digit, whose jmp CHROUT
        and #$0f                ; returns to print_hex's caller
_digit
        tax
        lda hex_digits,x
        jmp CHROUT
hex_digits                      ; '0'-'9', 'A'-'F' (PETSCII, upper case in this set)
        .byte $30, $31, $32, $33, $34, $35, $36, $37, $38, $39
        .byte $c1, $c2, $c3, $c4, $c5, $c6

; Waits X jiffies (1 or more; the first may be short: it ends at the next tick).
; Clobbers A, X.
wait_jiffies
-       lda JIFFY_LO
-       cmp JIFFY_LO            ; until the jiffy clock ticks (the KERNAL's interrupt)
        beq -
        dex
        bne --
        rts

; ---------------------------------------------------------------- texts

; The texts: PETSCII (64tass -a), for the upper/lower case set (t_title switches to it).
; .null: zero-terminated, for print. A text of several screen lines has a source line each:
; .text for the first ones, .null (the one zero) on the last.

file_name
        .text "picosid.upd1"    ; (-a: PETSCII, as the directory shows it; load_part puts
file_name_end                   ; the part's number last)
magic   .byte $50, $53, $46, $57    ; "PSFW" in ASCII: the header frame's first 4 bytes

t_title     .text CLEAR, LOWER, CYAN
            .null "picoflash: picosid firmware update", RETURN, RETURN, GREY
t_no_board  .null RED, "No picosid found in the SID socket.", RETURN, GREY
t_searching .null "Looking for picosid boards...", RETURN
t_board_at  .null "picosid found at "
t_boards    .null "picosids found:", RETURN
t_which     .null "Which one to update? (the number)", RETURN
t_model_open .null " ("
t_6581      .null "6581 mode)", RETURN
t_8580      .null "8580 mode)", RETURN
t_no_file   .text RED, "Can't load the update PICOSID.UPD1", RETURN
            .null "from this disk.", RETURN, GREY
t_version   .null RETURN, "Update file: version ", WHITE
t_size      .null GREY, RETURN, "Firmware: "
t_kb        .null " KB, "
t_frames    .null " frames.", RETURN
t_ask       .null RETURN, "Update the board's firmware? (Y/N)", RETURN
t_starting  .null RETURN, "Updating: keep the power on.", RETURN
t_no_mode   .text RED, "The board doesn't answer: its firmware", RETURN
            .null "has no update mode yet (USB only).", RETURN, GREY
t_frame     .null "Frame "
t_of        .null " of "
t_retries   .null ", sent again: "
t_spaces    .null "   "
t_st_read   .null "Loading the next part"
t_st_send   .null "Sending          "
t_st_board  .null "The board writes "
t_st_done   .null "Done             "
t_done      .text RETURN, GREEN, "Done: the image is in the board's", RETURN
            .null "flash, checked.", RETURN, GREY
t_rebooting .null "The board restarts into it...", RETURN
t_answer    .null RETURN, "The board answered $"
t_failed    .text RED, "The update stopped. The board restarts", RETURN
            .null "with the firmware it had.", RETURN, GREY
t_gave_up   .null RETURN, RED, "No good answer after 8 tries.", RETURN, GREY
t_read_error .text RETURN, RED, "Can't load the update's next part", RETURN
             .null "(missing, or from another update).", RETURN, GREY
t_back      .null "The board is back.", RETURN
t_not_back  .text RED, "The board doesn't answer. It goes back", RETURN
            .null "to the firmware it had by itself.", RETURN, GREY
t_kept      .null GREEN, "The new firmware is confirmed: it stays.", RETURN, GREY
t_old       .text RED, "The new firmware didn't start: the", RETURN
            .null "board runs the one it had.", RETURN, GREY
t_no_confirm .text RED, "No answer to the confirm: the board goes", RETURN
             .null "back to the firmware it had.", RETURN, GREY
t_key       .null RETURN, "Press a key.", RETURN

; the statuses' names, from ST_READY ($A0) on: one address each (print_status), then
; s_unknown for any other value
status_texts
        .word s_ready, s_busy, s_ok, s_crc, s_order, s_header, s_inflate, s_flash
        .word s_verify, s_no_header, s_done, s_kind, s_no_slots, s_trial, s_not_trial
status_count = (* - status_texts) / 2
        .word s_unknown
s_ready     .null RETURN, RED, "Unexpected: ready.", RETURN, GREY
s_busy      .null RETURN, RED, "Unexpected: busy.", RETURN, GREY
s_ok        .null RETURN, RED, "Unexpected: OK.", RETURN, GREY
s_crc       .null RETURN, RED, "CRC error.", RETURN, GREY
s_order     .null RETURN, RED, "Frames out of order.", RETURN, GREY
s_header    .text RETURN, RED, "The board refused the image", RETURN
            .null "(not a picosid image, or too big).", RETURN, GREY
s_inflate   .null RETURN, RED, "The packed image is broken.", RETURN, GREY
s_flash     .null RETURN, RED, "The board's flash didn't take a sector.", RETURN, GREY
s_verify    .null RETURN, RED, "The image in the flash isn't right.", RETURN, GREY
s_no_header .null RETURN, RED, "Data before the header.", RETURN, GREY
s_done      .null RETURN, RED, "Unexpected: done.", RETURN, GREY
s_kind      .null RETURN, RED, "Unknown frame kind.", RETURN, GREY
s_no_slots  .text RETURN, RED, "The board has no firmware slots yet:", RETURN
            .text "install them over USB once", RETURN
            .null "(docs/firmware-update.md).", RETURN, GREY
s_trial     .text RETURN, RED, "The board's firmware is on trial (not", RETURN
            .text "confirmed). It goes back to the old one", RETURN
            .null "within 30 s; then try again.", RETURN, GREY
s_not_trial .null RETURN, RED, "Nothing to confirm.", RETURN, GREY
s_unknown   .null RETURN, RED, "Unknown answer.", RETURN, GREY

; ---------------------------------------------------------------- variables

; In the program (initial values loaded with it); written as the comments say.
base_lo     .byte 0             ; the base set_base moves the accesses to (find_boards,
base_hi     .byte $d4           ; choose_board, the test build's TEST_BASE)
board_count .byte 0             ; find_boards: the boards found
boards_lo   .fill MAX_BOARDS    ; and their bases, one byte each
boards_hi   .fill MAX_BOARDS
boards_model .fill MAX_BOARDS   ; '6'/'8' (ASCII)
found_model .byte 0             ; find_boards: identify's model, until the board is new
id_wait     .byte 0             ; identify's polls, in 256s
chosen      .byte 0             ; choose_board: the board's index (0-); its list's counter
board_x     .byte 0             ; print_board: its X
want        .byte 0             ; the frame number (low byte) an answer must carry
tries       .byte 0             ; sends of this frame; wait_board: its tries left
retries     .byte 0             ; frames sent again in all (shown)
part_no     .byte 0             ; the part loaded (1-), 0: none yet
part_count  .byte 0             ; the parts (part 1's head)
image_crc   .fill 4             ; the image's CRC-32 (part 1's head)
src         .word 0             ; the next frame in the loaded part
part_end    .word 0             ; its end + 1
frame_src   .word 0             ; where the frame in frame_buf starts in the part
crc_fails   .byte 0             ; this frame's CRC errors (2: its part loaded again)
load_tries  .byte 0             ; LOADs left for this part
load_end    .word 0             ; LOAD's end (+1): must be the head's
limit       .word 0             ; wait_answer: the jiffies it waits
waited      .word 0             ; and the jiffies waited so far
last_jiffy  .byte 0             ; and the jiffy clock's last value seen
total       .word 0             ; the data frames (the header's)
kbytes      .byte 0             ; show_header's scratch
ascii_left  .byte 0             ; print_ascii's count
sent_any    .byte 0             ; the test build: READY given
frame_head  .fill FRAME_HEAD_LEN    ; the frame: kind, number (2), length (2) (read_frame,
                                ; send_reboot)
showing     .byte 0             ; the progress area is up
frames_done .word 0             ; show_progress: the data frames taken
scaled      .word 0             ; and its bar: done * 40
step        .word 0             ; (c + 1) * total

; every configuration register access's operand address (set_base), 2 bytes each: the cfg
; macro puts one here for each access it assembles
patch_table
        .dsection patches
patch_end                       ; (set_base stops here)

; the frame's data and CRC (up to FRAME_MAX + 2 = 4098 bytes; read_frame and send_reboot
; write it): after the program, on a page, so send_frame's (ptr),y reads never cross a page
; (a steady 14 cycles a byte). Not part of the file: PART_BUF follows it.
        .align 256
frame_buf
        .cerror PART_BUF + PART_MAX > PART_TOP, "a part of PART_MAX bytes doesn't fit"
