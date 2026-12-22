; readtest: checks the SID's read registers on the board; results in $c000-$c1ff, which the
; PC fetches over the U64's REST API (/v1/machine:readmem). $c1ff = $5a when done.
;
;   $c000  write $a5 to $d400, read $d400 at once        (the bus value: $a5)
;   $c001  the same after ~10000 cycles                   (faded on a 6581: $00)
;   $c002  write $3c to $d405, read $d41d (no register)   (the bus value: $3c)
;   $c003  read $d419 (POTX), $c004 $d41a (POTY)
;   $c010  64 reads of OSC3, voice 3 sawtooth, ~115 cycles apart     (rising, wrapping)
;   $c050  64 reads of ENV3, voice 3 attack 2 gate on, ~210 cycles apart       (rising)
;   $c090  64 reads of OSC3, voice 3 noise, ~115 cycles apart                  (random)
;   $c0d0  64 reads of ENV3 after gate off, release 2, ~210 cycles apart      (falling)
;
; Build: 64tass -C -a -o readtest.prg readtest.asm

SID_V1_FREQ_LO = $d400          ; write-only: reads the bus value
SID_V1_AD      = $d405          ; voice 1 attack/decay, write-only
SID_V3_FREQ_LO = $d40e
SID_V3_FREQ_HI = $d40f
SID_V3_CONTROL = $d412          ; voice 3: waveform bits 4-7, gate bit 0
SID_V3_AD      = $d413          ; voice 3 attack (high nibble), decay (low)
SID_V3_SR      = $d414          ; voice 3 sustain (high nibble), release (low)
SID_POTX       = $d419
SID_POTY       = $d41a
SID_OSC3       = $d41b          ; voice 3's waveform output, top 8 bits
SID_ENV3       = $d41c          ; voice 3's envelope
SID_1D         = $d41d          ; no register on a real SID: reads the bus value
SID_LAST       = $18            ; the last write register ($D418)
GATE           = $01            ; control register bits
WAVE_SAW       = $20
WAVE_NOISE     = $80
VIC_BORDER     = $d020
DONE_MARK      = $5a            ; results+$1ff once every test has run
READS          = 64             ; reads per voice 3 test

results = $c000                 ; the results (above), $c000-$c1ff; read over REST

; The BASIC line "10 SYS 2061": SYS jumps to start ($080D).
        * = $0801
        .word basic_end, 10             ; 10 SYS 2061
        .byte $9e
        .text "2061"
        .byte 0
basic_end
        .word 0                         ; no next line: the end of the program

; start: interrupts off, SID cleared, then each test in turn; ends in a loop with a
; flickering border (reset to leave). Interrupts stay off so the gaps between reads hold.
start
        sei
        lda #0
        sta results+$1ff
        jsr clear_sid

; The bus value: a write, then reads of write-only registers.
        lda #$a5
        sta SID_V1_FREQ_LO
        lda SID_V1_FREQ_LO
        sta results
        ; again after ~10000 cycles (40 x ~250): past a 6581's fade time
        ldx #40                         ; ~10000 cycles
_wait_fade
        jsr wait_250
        dex
        bne _wait_fade
        lda SID_V1_FREQ_LO
        sta results+1
        ; a new bus value through another register, read back from $1D
        lda #$3c
        sta SID_V1_AD
        lda SID_1D
        sta results+2
        ; the paddles
        lda SID_POTX
        sta results+3
        lda SID_POTY
        sta results+4

; OSC3 on a sawtooth: voice 3 at $1000, gate off; about 115 cycles between reads.
        lda #$00
        sta SID_V3_FREQ_LO
        lda #$10
        sta SID_V3_FREQ_HI
        lda #WAVE_SAW
        sta SID_V3_CONTROL
        ldx #0
_saw_loop
        lda SID_OSC3
        sta results+$10,x
        jsr wait_100
        inx
        cpx #READS
        bne _saw_loop

; ENV3: attack 2, decay 0, sustain $f, release 2, gate on; about 210 cycles between reads.
        lda #$20
        sta SID_V3_AD
        lda #$f2
        sta SID_V3_SR
        lda #WAVE_SAW | GATE
        sta SID_V3_CONTROL
        ldx #0
_env_loop
        lda SID_ENV3
        sta results+$50,x
        jsr wait_100
        jsr wait_100
        inx
        cpx #READS
        bne _env_loop

; OSC3 on noise at the top frequency ($ffff), gate still on; about 115 cycles between reads.
        lda #$ff
        sta SID_V3_FREQ_LO
        sta SID_V3_FREQ_HI
        lda #WAVE_NOISE | GATE
        sta SID_V3_CONTROL
        ldx #0
_noise_loop
        lda SID_OSC3
        sta results+$90,x
        jsr wait_100
        inx
        cpx #READS
        bne _noise_loop

; ENV3 falling: gate off (release 2, from the sustain level); ~210 cycles between reads.
        lda #WAVE_NOISE
        sta SID_V3_CONTROL
        ldx #0
_release_loop
        lda SID_ENV3
        sta results+$d0,x
        jsr wait_100
        jsr wait_100
        inx
        cpx #READS
        bne _release_loop

        ; done: the SID silent, the mark for the PC, then a flickering border
        jsr clear_sid
        lda #DONE_MARK
        sta results+$1ff
_finished
        inc VIC_BORDER
        jmp _finished

; wait_100: about 100 cycles (with the JSR and RTS). Clobbers Y.
wait_100
        ldy #17
_loop
        dey
        bne _loop
        rts

; wait_250: about 250 cycles (with the JSR and RTS). Clobbers Y.
wait_250
        ldy #47
_loop
        dey
        bne _loop
        rts

; clear_sid: all SID registers ($D400-$D418) to zero. Out: A = 0, Y = $FF.
clear_sid
        lda #0
        ldy #SID_LAST
_loop
        sta SID_V1_FREQ_LO,y
        dey
        bpl _loop
        rts
