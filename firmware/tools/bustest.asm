; bustest: the picosid's register answers under load (a test for the C64 crash during
; firmware updates, docs/firmware-update.md).
;
; Identifies the board at $D400 ("PICOSID" to $D41D: it answers 'P', '6'/'8', 1 on
; $D41D-$D41F until the next write), then only reads those three registers in a tight loop,
; as picoflash waits for an answer, and checks every answer. Meanwhile the board can do
; flash work (its console's 'F'). The top line, in hex:
;
;   the polls (24 bits) / the wrong answers (16 bits) / the jiffy clock's low byte
;
; Wrong answers are logged at $C000: $1D, $1E, $1F as that poll read them, the polls' low
; byte (up to 63 entries of 4 bytes; error_count goes on counting). The KERNAL's interrupt
; runs all the time (the jiffy clock moves). Never ends: reset to stop.
;
; Build: 64tass -C -a -o bustest.prg bustest.asm
;
; Copyright 2026 Jarkko Lehti. GPL v2 or later.

SID_ANSWER  = $d41d             ; $D41D-$D41F: the identify answer
C128_SPEED  = $d030             ; a C128's bit 0 = 2 MHz ($FF on a C64)
SCREEN      = $0400
JIFFY_LO    = $a2               ; the KERNAL's jiffy clock ($A0-$A2), low byte: +1 per IRQ
LOG         = $c000             ; the wrong answers, 4 bytes each
LOG_ENTRIES = 63                ; (x 4 fits in X)
ANSWER_SIGN = $50               ; 'P' in ASCII
ID_VERSION  = 1                 ; the protocol version (sidconfig.h)
ID_LENGTH   = 7                 ; "PICOSID": the bytes in id_string
SC_QUESTION = $3f               ; '?' as a screen code
NO_BOARD_AT = SCREEN + 0*40 + 39  ; where the '?' goes: the top line's last column

; zero page: $FB-$FE are free (neither BASIC nor the KERNAL uses them)
polls       = $fb               ; 3 bytes: $fb-$fd
model       = $fe               ; the '6'/'8' the board answered first

; The BASIC line "10 SYS 2061": SYS jumps to start ($080D).
        * = $0801
        .word basic_end, 10     ; the link to the next line, the line number
        .byte $9e               ; SYS
        .text "2061"
        .byte 0                 ; the end of the line
basic_end
        .word 0                 ; no next line: the end of the program

; start: sets 1 MHz on a C128, clears the counters and the log, identifies the board and
; falls into the poll loop. No board: a '?' in the top right corner, and it stops there.
; Interrupts stay on (the KERNAL's IRQ, which never touches the SID).
start
        ; a C128 (C64 mode): 1 MHz (bit 0 only; a C64 reads $FF)
        lda C128_SPEED
        cmp #$ff
        beq +
        and #$fe
        sta C128_SPEED
+
        ; the counters and the log
        lda #0
        sta polls
        sta polls+1
        sta polls+2
        sta error_count
        sta error_count+1
        sta log_pos
        ; identify: "PICOSID" to $D41D, then wait for 'P' (the answer comes within ~30 us)
        ldx #0
_send_id
        lda id_string,x
        sta SID_ANSWER
        inx
        cpx #ID_LENGTH
        bne _send_id
        ; the wait: up to 256 reads, 13 cycles apart (~3.3 ms; the protocol says up to 2 ms)
        ldx #0
_wait_answer
        lda SID_ANSWER
        cmp #ANSWER_SIGN
        beq _found
        dex
        bne _wait_answer
        ; no board: "?" in the corner, and stop here
        lda #SC_QUESTION
        sta NO_BOARD_AT
-       jmp -
_found
        lda SID_ANSWER+1        ; '6' or '8': every answer must match it from now on
        sta model

; The poll loop: the three registers, each compared; a wrong answer is counted and logged.
; Never returns. The board keeps its answer up as long as nothing writes to the SID, and
; nothing here does.
poll
        ; read all three first (the log keeps what was read), then check them
        lda SID_ANSWER
        sta read_1d
        ldx SID_ANSWER+1
        stx read_1e
        ldy SID_ANSWER+2
        sty read_1f
        cmp #ANSWER_SIGN
        bne _wrong
        cpx model
        bne _wrong
        cpy #ID_VERSION
        bne _wrong
_counted
        ; one more poll (24 bits); every 256th: the top line
        inc polls
        bne poll
        inc polls+1
        bne +
        inc polls+2
+       jsr show
        jmp poll
_wrong
        ; count it, and log what this poll read
        inc error_count
        bne +
        inc error_count+1
+       ldx log_pos
        cpx #LOG_ENTRIES * 4
        bcs _counted            ; the log is full: only counted
        ; a log entry: the three reads and the polls' low byte, at LOG + log_pos
        lda read_1d
        sta LOG,x
        lda read_1e
        sta LOG+1,x
        lda read_1f
        sta LOG+2,x
        lda polls
        sta LOG+3,x
        ; log_pos on to the next entry
        txa
        clc
        adc #4
        sta log_pos
        jmp _counted

; The top line: polls (6 hex digits), wrong answers (4), the jiffy clock's low byte (2).
; Clobbers A, X, Y.
show
        ; the polls at columns 0-5, high byte first
        ldy #0
        lda polls+2
        jsr put_hex
        lda polls+1
        jsr put_hex
        lda polls
        jsr put_hex
        ; a blank column, then the wrong answers at columns 7-10
        iny
        lda error_count+1
        jsr put_hex
        lda error_count
        jsr put_hex
        ; a blank column, then the jiffy clock at columns 12-13 (it moves: the IRQ runs)
        iny
        lda JIFFY_LO
        jmp put_hex

; Puts A as two hex digits (screen codes) at SCREEN + Y; Y moves on by 2. Clobbers A, X.
put_hex
        ; the high nibble first: shifted down, then looked up
        pha
        lsr a
        lsr a
        lsr a
        lsr a
        tax
        lda hex_codes,x
        sta SCREEN,y
        iny
        ; then the low nibble
        pla
        and #$0f
        tax
        lda hex_codes,x
        sta SCREEN,y
        iny
        rts

hex_codes   .byte $30, $31, $32, $33, $34, $35, $36, $37, $38, $39    ; screen codes 0-9
            .byte $01, $02, $03, $04, $05, $06                        ; A-F
id_string   .byte $50, $49, $43, $4f, $53, $49, $44                    ; "PICOSID" in ASCII
error_count .word 0             ; the wrong answers so far (16 bits; written by poll)
log_pos     .byte 0             ; the next log entry's offset from LOG (0-252, step 4)
read_1d     .byte 0             ; the last poll's three reads
read_1e     .byte 0
read_1f     .byte 0
