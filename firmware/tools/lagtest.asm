; lagtest: write $a5 + n to $d400, read $d400 after a growing number of NOPs (2 cycles each)
        * = $0801
        .word basicEnd, 10
        .byte $9e
        .text "2061"
        .byte 0
basicEnd
        .word 0
start
        sei
        lda #0
        sta $c1ff
        ldx #0
oneDelay
        txa
        sta $d400               ; the bus value: x
        stx count
        ldy count
delay
        dey                     ; 5 cycles a step
        bpl delay
        lda $d400
        sta $c000,x
        ldy #0
fade                            ; let it fade (~13000 cycles)
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        dey
        bne fade
        inx
        cpx #64
        bne oneDelay
        lda #$5a
        sta $c1ff
done
        jmp done
count   .byte 0
