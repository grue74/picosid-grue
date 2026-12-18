; readtest: checks the SID's read registers on the board; results in $c000-$c1ff, which the PC
; fetches over the U64's REST API (/v1/machine:readmem). $c1ff = $5a when done.
;
;   $c000  write $a5 to $d400, read $d400 at once        (the bus value: $a5)
;   $c001  the same after ~10000 cycles                   (faded on a 6581: $00)
;   $c002  write $3c to $d405, read $d41d (no register)   (the bus value: $3c)
;   $c003  read $d419 (POTX), $c004 $d41a (POTY)
;   $c010  64 reads of OSC3, voice 3 sawtooth, ~100 cycles apart     (rising, wrapping)
;   $c050  64 reads of ENV3, voice 3 attack 2 gate on, ~200 cycles apart (rising to $ff)
;   $c090  64 reads of OSC3, voice 3 noise                            (random)
;   $c0d0  64 reads of ENV3 after gate off, decay/release 2           (falling to $00)

        * = $0801
        .word basicEnd, 10              ; 10 SYS 2061
        .byte $9e
        .text "2061"
        .byte 0
basicEnd
        .word 0

results = $c000

; Start: interrupts off, SID cleared, then each test in turn.
start
        sei
        lda #0
        sta results+$1ff
        jsr clearSid

; The bus value: a write, then reads of write-only registers.
        lda #$a5
        sta $d400
        lda $d400
        sta results
        ldx #40                         ; ~10000 cycles
waitFade
        jsr wait250
        dex
        bne waitFade
        lda $d400
        sta results+1
        lda #$3c
        sta $d405
        lda $d41d
        sta results+2
        lda $d419
        sta results+3
        lda $d41a
        sta results+4

; OSC3 on a sawtooth: voice 3 at $1000, about 100 cycles between reads.
        lda #$00
        sta $d40e
        lda #$10
        sta $d40f
        lda #$20
        sta $d412
        ldx #0
sawLoop
        lda $d41b
        sta results+$10,x
        jsr wait100
        inx
        cpx #64
        bne sawLoop

; ENV3: attack 2, sustain $f, gate on; about 200 cycles between reads.
        lda #$20
        sta $d413
        lda #$f2
        sta $d414
        lda #$21
        sta $d412
        ldx #0
envLoop
        lda $d41c
        sta results+$50,x
        jsr wait100
        jsr wait100
        inx
        cpx #64
        bne envLoop

; OSC3 on noise at full speed.
        lda #$ff
        sta $d40e
        sta $d40f
        lda #$81
        sta $d412
        ldx #0
noiseLoop
        lda $d41b
        sta results+$90,x
        jsr wait100
        inx
        cpx #64
        bne noiseLoop

; ENV3 falling: gate off (release 2, from the sustain level).
        lda #$80
        sta $d412
        ldx #0
releaseLoop
        lda $d41c
        sta results+$d0,x
        jsr wait100
        jsr wait100
        inx
        cpx #64
        bne releaseLoop

        jsr clearSid
        lda #$5a
        sta results+$1ff
finished
        inc $d020
        jmp finished

; About 100 cycles (with the JSR and RTS).
wait100
        ldy #17
wait100Loop
        dey
        bne wait100Loop
        rts

; About 250 cycles.
wait250
        ldy #47
wait250Loop
        dey
        bne wait250Loop
        rts

; All SID registers to zero.
clearSid
        lda #0
        ldy #$18
clearRegister
        sta $d400,y
        dey
        bpl clearRegister
        rts
