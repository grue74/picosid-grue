; sidtype: what SID-model detection sees on the board. Results in $c000-$c1ff, which the PC
; fetches over the U64's REST API (/v1/machine:readmem). $c1ff = $5a when done.
;
;   $c000-$c017  the 1541 Ultimate player's detectSidModel (Wilfred Bos), 8 times: the
;                result (0 = 8580, 1 = 6581, 2 = unknown), its first OSC3 read and its
;                second ($03 on a real SID; $ee: not reached)
;   $c020-$c02f  the same sequence ($d412 = $48 test bit, freq $4800, $d412 = $24), then
;                OSC3 read 4 + 2k cycles after the $d412 write, k = 0-15. A real 6581 gives
;                (4 + 2k) * $48 >> 8, an 8580 one cycle less: (3 + 2k) * $48 >> 8.

        * = $0801
        .word basicEnd, 10              ; 10 SYS 2061
        .byte $9e
        .text "2061"
        .byte 0
basicEnd
        .word 0

results = $c000

; Start: interrupts off, the SID cleared, then the two tests.
start
        sei
        lda #0
        sta results+$1ff
        ldx #$18
-       sta $d400,x
        dex
        bpl -

; detectSidModel 8 times
        ldy #0
-       jsr detectSidModel
        sta results,y
        lda firstRead
        sta results+1,y
        lda secondRead
        sta results+2,y
        iny
        iny
        iny
        cpy #24
        bne -

; the delay sweep: one routine per k (k nops between the write and the read)
        .for k = 0, k < 16, k += 1
        jsr waitLine
        lda #0
        sta $d40e
        lda #$48
        sta $d412
        sta $d40f
        lsr
        sta $d412
        .rept k
        nop
        .endrept
        lda $d41b
        sta results+$20+k
        .next

        lda #$5a
        sta results+$1ff
        jmp *

; waitLine: wait for raster line $ff (not a bad line)
waitLine
        lda #$ff
-       cmp $d012
        bne -
        rts

; detectSidModel from the 1541 Ultimate's SID player (software/6502/sidcrt/player/advanced/
; detection.asm, Wilfred Bos / Gideon Zweijtzer), unchanged but for keeping the reads (stored
; after them: the timing is the original's).
; Output A: 0 = 8580, 1 = 6581, 2 = unknown.
detectSidModel
        lda #$ee
        sta secondRead
        lda #$ff        ; make sure the check is not done on a bad line
-       cmp $d012
        bne -
        lda #$48        ; test bit should be set
        sta $d412
        sta $d40f
        lsr             ; activate sawtooth waveform
        sta $d412
        lda $d41b
        tax
        and #$fe
        bne unknownSid  ; unknown SID chip, most likely emulated or no SID in socket
        lda $d41b       ; try to read another time where the value should always be $03
        sta secondRead  ; (kept after the read: the timing as in the original)
        cmp #$03
        beq +
unknownSid
        stx firstRead
        ldx #$02
+       txa
        cpx #$02
        beq +
        stx firstRead
+       rts

firstRead
        .byte 0
secondRead
        .byte 0
