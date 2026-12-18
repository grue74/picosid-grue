; idtest: the identify on the board (docs/config-protocol.md). Results in $c000-$c1ff, which
; the PC fetches over the U64's REST API (/v1/machine:readmem). $c1ff = $5a when done.
;
;   $c000-$c002  "PICOSID" to $d41d, then $d41d-$d41f read at once (core 0 may not have
;                seen the string yet: may read the bus value, 'D')
;   $c003-$c005  the same, then polled: $d41d-$d41f once $d41d = 'P' and $d41e = '6'/'8'
;   $c006/$c007  the poll's count (reads of $d41d, 16-bit; $ffff = not found)
;   $c008-$c00a  after a write of $11 to $d400 and ~1 ms: $d41d-$d41f (the bus value, $11)
;   $c00b        the PD-SID's detect: 'P' to $d41d, 'D' to $d41e, $d41d at once (never 'S')
;   $c00c        the same after ~1 ms
;   $c00d        the same right after a picosid identify (its answer is up, then the write)

        * = $0801
        .word basicEnd, 10              ; 10 SYS 2061
        .byte $9e
        .text "2061"
        .byte 0
basicEnd
        .word 0

results = $c000

; Start: interrupts off, the SID cleared, then the tests in turn.
start
        sei
        lda #0
        sta results+$1ff
        ldx #$18
-       sta $d400,x
        dex
        bpl -

; at once
        jsr sendId
        lda $d41d
        sta results+0
        lda $d41e
        sta results+1
        lda $d41f
        sta results+2
        jsr wait1ms

; polled
        jsr sendId
        jsr pollId
        lda $d41d
        sta results+3
        lda $d41e
        sta results+4
        lda $d41f
        sta results+5
        lda pollCount
        sta results+6
        lda pollCount+1
        sta results+7

; a write takes the answer away
        lda #$11
        sta $d400
        jsr wait1ms
        lda $d41d
        sta results+8
        lda $d41e
        sta results+9
        lda $d41f
        sta results+10

; the PD-SID's detect isn't answered
        jsr wait1ms
        lda #$50         ; 'P' in ASCII (64tass's 'P' would be PETSCII $d0)
        sta $d41d
        lda #$44         ; 'D'
        sta $d41e
        lda $d41d
        sta results+11
        jsr wait1ms
        lda $d41d
        sta results+12
        jsr sendId
        jsr pollId
        lda #$50         ; 'P' in ASCII (64tass's 'P' would be PETSCII $d0)
        sta $d41d
        lda #$44         ; 'D'
        sta $d41e
        lda $d41d
        sta results+13

        lda #$5a
        sta results+$1ff
        jmp *

; sendId: "PICOSID" to $d41d (upper case: the same in ASCII and PETSCII)
sendId
        ldx #0
-       lda idString,x
        sta $d41d
        inx
        cpx #7
        bne -
        rts

idString
        .byte $50, $49, $43, $4f, $53, $49, $44

; pollId: read until $d41d = 'P' and $d41e = '6' or '8', at most 65535 times (~1.3 s);
; pollCount = the reads, $ffff = not found
pollId
        lda #0
        sta pollCount
        sta pollCount+1
-       lda $d41d
        cmp #$50
        bne next
        lda $d41e
        cmp #$36
        beq found
        cmp #$38
        beq found
next    inc pollCount
        bne -
        inc pollCount+1
        bne -
        lda #$ff
        sta pollCount
        sta pollCount+1
found   rts

pollCount
        .word 0

; wait1ms: about 1000 cycles
wait1ms
        ldx #200
-       dex
        bne -
        rts
