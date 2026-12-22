; sidtype: what SID-model detection sees on the board. Results in $c000-$c1ff, which the PC
; fetches over the U64's REST API (/v1/machine:readmem). $c1ff = $5a when done.
;
;   $c000-$c017  the 1541 Ultimate player's detectSidModel (Wilfred Bos), 8 times: the
;                result (0 = 8580, 1 = 6581, 2 = unknown), its first OSC3 read and its
;                second ($03 on a real SID; $ee: not reached)
;   $c020-$c02f  the same sequence ($d412 = $48 test bit, freq $4800, $d412 = $24), then
;                OSC3 read 4 + 2k cycles after the $d412 write, k = 0-15. A real 6581 gives
;                (4 + 2k) * $48 >> 8, an 8580 one cycle less: (3 + 2k) * $48 >> 8.
;
; Build: 64tass -C -a -o sidtype.prg sidtype.asm

SID_BASE       = $d400          ; the first SID register
SID_LAST       = $18            ; the last write register ($D418)
SID_V3_FREQ_LO = $d40e
SID_V3_FREQ_HI = $d40f
SID_V3_CONTROL = $d412          ; voice 3: waveform bits 4-7, test bit 3, gate bit 0
SID_OSC3       = $d41b          ; voice 3's waveform output, top 8 bits
VIC_RASTER     = $d012          ; the raster line's low 8 bits
DETECT_RUNS    = 8              ; detect_sid_model runs, 3 result bytes each
DONE_MARK      = $5a            ; results+$1ff once both tests have run
NOT_REACHED    = $ee            ; second_read's value when the second read didn't happen

results = $c000                 ; the results (above), $c000-$c1ff; read over REST

; The BASIC line "10 SYS 2061": SYS jumps to start ($080D).
        * = $0801
        .word basic_end, 10             ; 10 SYS 2061
        .byte $9e
        .text "2061"
        .byte 0
basic_end
        .word 0                         ; no next line: the end of the program

; start: interrupts off, the SID cleared, then the two tests; stops in a loop at the end
; (reset to leave). Interrupts stay off: both tests count cycles.
start
        sei
        ; not done yet; all SID registers to zero
        lda #0
        sta results+$1ff
        ldx #SID_LAST
-       sta SID_BASE,x
        dex
        bpl -

; detect_sid_model 8 times: its result and both reads, 3 bytes a run (Y steps by 3)
        ldy #0
_detect_runs
        jsr detect_sid_model
        sta results,y
        lda first_read
        sta results+1,y
        lda second_read
        sta results+2,y
        iny
        iny
        iny
        cpy #DETECT_RUNS * 3
        bne _detect_runs

; the delay sweep: the sequence written out 16 times by the assembler, with k NOPs
; between the write and the read in copy k (no loop: a loop would add its own cycles).
; Each copy starts on raster line $ff. The $d412 write releases the test bit with the
; sawtooth on ($24 = $48 >> 1); the read is 4 + 2k cycles after that write's cycle.
        .for k = 0, k < 16, k += 1
        jsr wait_line
        lda #0
        sta SID_V3_FREQ_LO
        lda #$48
        sta SID_V3_CONTROL
        sta SID_V3_FREQ_HI
        lsr
        sta SID_V3_CONTROL
        .rept k
        nop
        .endrept
        lda SID_OSC3
        sta results+$20+k
        .next

        ; done: the mark for the PC, then wait here
        lda #DONE_MARK
        sta results+$1ff
        jmp *

; wait_line: wait for raster line $ff (in the lower border, not a bad line: no cycles
; stolen from the timed code that follows). Returns at once if already on it. Clobbers A.
wait_line
        lda #$ff
-       cmp VIC_RASTER
        bne -
        rts

; detect_sid_model: detectSidModel from the 1541 Ultimate's SID player
; (software/6502/sidcrt/player/advanced/detection.asm, Wilfred Bos / Gideon Zweijtzer),
; unchanged but for keeping the reads (stored after them: the timing is the original's).
; Output A: 0 = 8580, 1 = 6581, 2 = unknown; first_read and second_read: the OSC3 reads.
; Clobbers X; keeps Y.
detect_sid_model
        lda #NOT_REACHED
        sta second_read
        lda #$ff        ; make sure the check is not done on a bad line
-       cmp VIC_RASTER
        bne -
        lda #$48        ; test bit should be set
        sta SID_V3_CONTROL
        sta SID_V3_FREQ_HI
        lsr             ; activate sawtooth waveform
        sta SID_V3_CONTROL
        lda SID_OSC3
        tax
        and #$fe
        bne _unknown_sid ; unknown SID chip, most likely emulated or no SID in socket
        lda SID_OSC3    ; try to read another time where the value should always be $03
        sta second_read ; (kept after the read: the timing as in the original)
        cmp #$03
        beq +
        ; unknown: keep the first read, the result 2
_unknown_sid
        stx first_read
        ldx #$02
        ; X = the first read (0 or 1) is the model, or 2 = unknown; keep a model's read
+       txa
        cpx #$02
        beq +
        stx first_read
+       rts

first_read                      ; detect_sid_model's first OSC3 read
        .byte 0
second_read                     ; its second read, or $ee if it didn't get there
        .byte 0
