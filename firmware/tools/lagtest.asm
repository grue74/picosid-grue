; lagtest: how soon after a write the board reads back the new bus value. Round n (0-63)
; writes n to $d400 and reads $d400 back 5n + 16 cycles after the write (16-331 cycles);
; the read goes to $c000 + n, so every byte there should equal its offset. Each round
; writes a different value, so a late bus value shows as the previous round's.
; $c1ff = $5a when done.
;
; Build: 64tass -C -a -o lagtest.prg lagtest.asm

SID_BASE  = $d400               ; voice 1 frequency low: write-only, reads the bus value
results   = $c000               ; 64 bytes: the value read in each round
DONE_FLAG = $c1ff               ; $5a when done
DONE_MARK = $5a
ROUNDS    = 64

; The BASIC line "10 SYS 2061": SYS jumps to start ($080D).
        * = $0801
        .word basic_end, 10             ; 10 SYS 2061
        .byte $9e
        .text "2061"
        .byte 0
basic_end
        .word 0                         ; no next line: the end of the program

; start: the 64 rounds, then the done mark and a loop (reset to leave). X = the round.
; Interrupts off: the delays are counted in cycles and an IRQ would stretch them.
start
        sei
        lda #0
        sta DONE_FLAG
        ldx #0
_round
        ; the write: the round's number becomes the bus value
        txa
        sta SID_BASE
        ; the delay: Y = n, then n + 1 steps of dey/bpl (5 cycles each, the last 4).
        ; With the stx/ldy before it and the read's own 4 cycles: 5n + 16 cycles from the
        ; write to the read.
        stx delay_count
        ldy delay_count
_delay
        dey                     ; 5 cycles a step
        bpl _delay
        ; the read, kept for the PC
        lda SID_BASE
        sta results,x
        ; a pause between rounds: 256 x 21 cycles, ~5400 cycles
        ldy #0
_pause
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        dey
        bne _pause
        ; the next round
        inx
        cpx #ROUNDS
        bne _round
        ; done: the mark for the PC, then wait here
        lda #DONE_MARK
        sta DONE_FLAG
_done
        jmp _done

delay_count .byte 0             ; the round's number, to load into Y (written each round)
