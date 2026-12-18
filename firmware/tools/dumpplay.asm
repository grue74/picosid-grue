; dumpplay: plays a SID register dump on a C64 (or a U64), for tests of the board.
;
; dump2prg.py turns a dump ("delta register value" lines) into the table at `table`, and
; 64tass builds this file around it. Each entry is 3 bytes:
;   raster lines to wait (0-255), register (0-$18; $fe: none, a wait only; $ff: the end), value
; Writes are as exact as a raster line (63 cycles): the board's access log ('w') records what
; really arrived, so a PC reference is rendered from that, not from the dump.
;
; Interrupts are off and the ROMs banked out ($01 = $35) while it plays; the table runs from
; $0900 to $cfff at most.

        * = $0801
        .word basicEnd, 10              ; 10 SYS 2061
        .byte $9e
        .text "2061"
        .byte 0
basicEnd
        .word 0

tablePointer = $fb                      ; the entry being played

; Start: SID silent, no interrupts, then play the table.
start
        sei
        lda #$35                        ; RAM everywhere but the I/O
        sta $01
        lda #$7f                        ; no CIA interrupts
        sta $dc0d
        sta $dd0d
        lda $dc0d
        lda $dd0d
        jsr clearSid
        lda #<table
        sta tablePointer
        lda #>table
        sta tablePointer+1

; One entry: wait its raster lines, then write its register.
playEntry
        ldy #0
        lda (tablePointer),y            ; lines to wait
        tax
        beq writeRegister
waitLine
        lda $d012
sameLine
        cmp $d012
        beq sameLine
        dex
        bne waitLine
writeRegister
        iny
        lda (tablePointer),y            ; register
        cmp #$fe
        bcs notAWrite
        tax
        iny
        lda (tablePointer),y            ; value
        sta $d400,x
nextEntry
        clc
        lda tablePointer
        adc #3
        sta tablePointer
        bcc playEntry
        inc tablePointer+1
        jmp playEntry
notAWrite
        beq nextEntry                   ; $fe: a wait only
        jsr clearSid                    ; $ff: the end, silence and stop here
finished
        inc $d020                       ; a flickering border says "done"
        jmp finished

; All SID registers to zero.
clearSid
        lda #0
        ldx #$18
clearRegister
        sta $d400,x
        dex
        bpl clearRegister
        rts

        * = $0900
table
        .binary "dumpplay.bin"
