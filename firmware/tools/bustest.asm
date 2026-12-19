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
; byte (up to
; 63 entries of 4 bytes; error_count goes on counting). The KERNAL's interrupt runs all the
; time (the jiffy clock moves). Never ends: reset to stop.
;
; Build: 64tass -C -a -o bustest.prg bustest.asm
;
; Copyright 2026 Jarkko Lehti. GPL v2 or later.

SID_ANSWER  = $d41d             ; $D41D-$D41F: the identify answer
C128_SPEED  = $d030             ; a C128's bit 0 = 2 MHz ($FF on a C64)
SCREEN      = $0400
JIFFY_LO    = $a2
LOG         = $c000             ; the wrong answers, 4 bytes each
LOG_ENTRIES = 63              ; (x 4 fits in X)
ANSWER_SIGN = $50               ; 'P' in ASCII
ID_VERSION  = 1                 ; the protocol version (sidconfig.h)

; zero page (BASIC's FAC area, unused here)
polls       = $fb               ; 3 bytes: $fb-$fd
model       = $fe               ; the '6'/'8' the board answered first

        * = $0801
        .word basic_end, 10
        .byte $9e
        .text "2061"
        .byte 0
basic_end
        .word 0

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
-       lda id_string,x
        sta SID_ANSWER
        inx
        cpx #7
        bne -
        ldx #0
-       lda SID_ANSWER
        cmp #ANSWER_SIGN
        beq _found
        dex
        bne -
        ; no board: "?" in the corner, and stop here
        lda #$3f
        sta SCREEN + 39
-       jmp -
_found
        lda SID_ANSWER+1        ; '6' or '8': every answer must match it from now on
        sta model

; The poll loop: the three registers, each compared; a wrong answer is counted and logged.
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
        lda read_1d
        sta LOG,x
        lda read_1e
        sta LOG+1,x
        lda read_1f
        sta LOG+2,x
        lda polls
        sta LOG+3,x
        txa
        clc
        adc #4
        sta log_pos
        jmp _counted

; The top line: polls (6 hex digits), wrong answers (4), the jiffy clock's low byte (2).
; Clobbers A, X, Y.
show
        ldy #0
        lda polls+2
        jsr put_hex
        lda polls+1
        jsr put_hex
        lda polls
        jsr put_hex
        iny
        lda error_count+1
        jsr put_hex
        lda error_count
        jsr put_hex
        iny
        lda JIFFY_LO
        jmp put_hex

; Puts A as two hex digits (screen codes) at SCREEN + Y; Y moves on by 2. Clobbers A, X.
put_hex
        pha
        lsr a
        lsr a
        lsr a
        lsr a
        tax
        lda hex_codes,x
        sta SCREEN,y
        iny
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
error_count .word 0
log_pos     .byte 0
read_1d     .byte 0             ; the last poll's three reads
read_1e     .byte 0
read_1f     .byte 0
