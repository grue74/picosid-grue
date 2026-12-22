; dumpplay: plays a SID register dump on a C64 (or a U64), for tests of the board.
;
; dump2prg.py turns a dump ("delta register value" lines) into the table at `dump_table`,
; and 64tass builds this file around it. Each entry is 3 bytes:
;   raster lines to wait (0-255),
;   register (0-$18; $fe: none, a wait only; $ff: the end),
;   value
; Writes are as exact as a raster line (63 cycles): the board's access log ('w') records
; what really arrived, so a PC reference is rendered from that, not from the dump.
;
; Interrupts are off and the ROMs banked out ($01 = $35) while it plays; the table runs from
; $0900 to $cfff at most.
;
; Build: dump2prg.py runs 64tass -a -I <the .prg's folder>, where it writes dumpplay.bin.
; No -C there: the labels are case-insensitive.

CPU_PORT    = $01                       ; the 6510's memory configuration
RAM_AND_IO  = $35                       ; $01 value: RAM everywhere but the I/O at $D000
CIA1_ICR    = $dc0d                     ; CIA 1 interrupt control (IRQ)
CIA2_ICR    = $dd0d                     ; CIA 2 interrupt control (NMI)
CIA_ALL_OFF = $7f                       ; ICR value: bit 7 clear = disable bits 0-6
VIC_RASTER  = $d012                     ; the raster line's low 8 bits
VIC_BORDER  = $d020                     ; the border colour
SID_BASE    = $d400
SID_LAST    = $18                       ; the last write register ($D418)
ENTRY_SIZE  = 3                         ; bytes per table entry
REG_WAIT    = $fe                       ; register byte: no write, a wait only
REG_END     = $ff                       ; register byte: the end of the table

; The BASIC line "10 SYS 2061": SYS jumps to start ($080D).
        * = $0801
        .word basic_end, 10             ; 10 SYS 2061
        .byte $9e
        .text "2061"
        .byte 0
basic_end
        .word 0                         ; no next line: the end of the program

entry_ptr = $fb                         ; 2 bytes, zero page: the entry being played

; start: SID silent, no interrupts, then play the table. Never returns.
start
        ; interrupts off for good: the IRQ vector at $FFFE goes away with the KERNAL ROM,
        ; and an IRQ would upset the raster-line timing
        sei
        ; RAM everywhere but the I/O: the table reaches under the BASIC ROM ($A000-$BFFF)
        lda #RAM_AND_IO
        sta CPU_PORT
        ; no CIA interrupts; the reads acknowledge any that are already pending
        lda #CIA_ALL_OFF
        sta CIA1_ICR
        sta CIA2_ICR
        lda CIA1_ICR
        lda CIA2_ICR
        ; a silent SID, and the pointer at the first entry
        jsr clear_sid
        lda #<dump_table
        sta entry_ptr
        lda #>dump_table
        sta entry_ptr+1

; play_entry: one entry: wait its raster lines, then write its register; loops through the
; whole table. Y indexes the entry's three bytes; X counts the lines, then holds the
; register.
play_entry
        ldy #0
        lda (entry_ptr),y               ; lines to wait
        tax
        beq _write_register
        ; wait X line changes: each ends when $D012 moves on (the first may be partial)
_wait_line
        lda VIC_RASTER
_same_line
        cmp VIC_RASTER
        beq _same_line
        dex
        bne _wait_line
_write_register
        iny
        lda (entry_ptr),y               ; register
        cmp #REG_WAIT
        bcs _not_a_write                ; $fe or $ff: the flags of this cmp go along
        tax
        iny
        lda (entry_ptr),y               ; value
        sta SID_BASE,x
_next_entry
        ; entry_ptr += 3 (16 bits)
        clc
        lda entry_ptr
        adc #ENTRY_SIZE
        sta entry_ptr
        bcc play_entry
        inc entry_ptr+1
        jmp play_entry
_not_a_write
        beq _next_entry                 ; $fe: a wait only (Z still from the cmp)
        jsr clear_sid                   ; $ff: the end, silence and stop here
_finished
        inc VIC_BORDER                  ; a flickering border says "done"
        jmp _finished

; clear_sid: all SID registers ($D400-$D418) to zero. Out: A = 0, X = $FF.
clear_sid
        lda #0
        ldx #SID_LAST
_clear_register
        sta SID_BASE,x
        dex
        bpl _clear_register
        rts

; The table: dump2prg.py writes dumpplay.bin (3-byte entries as above, ended by a $ff
; register), up to $d000 - $0900 bytes. This code must stay below $0900.
        * = $0900
dump_table
        .binary "dumpplay.bin"
