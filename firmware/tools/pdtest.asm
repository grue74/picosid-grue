; pdtest.asm - tests picosid's answer to the Ultimate 64's PD-SID detect, faster than the
; U64 does it: 'P' to $D41D, 'D' to $D41E, then read $D41E (must be 'S') and $D41F (bit 0:
; 0 = 6581, 1 = 8580). A control round writes 'X' instead of 'P': $D41E must not read 'S'.
;
; Build: 64tass -C -a -o pdtest.prg pdtest.asm
;
; Results for REST (GET /v1/machine:readmem?address=C000&length=5), after 256 rounds each:
;   $C000 detect rounds that did NOT read 'S' (must be 0), $C001 the last $D41F read,
;   $C002 control rounds that read 'S' (must be 0), $C003 the last $D41E of a detect round,
;   $C004 $A5 when done
; The counts are 8 bits: 256 of 256 would wrap to 0. For the misses, $C003 = 'S' tells a
; pass from that; the control count has no such check.

SID_ID1   = $d41d               ; SID register $1D (unused on a real SID: the bus value)
SID_ID2   = $d41e               ; SID register $1E (the same)
SID_ID3   = $d41f               ; SID register $1F (the same)
CH_P      = $50                 ; 'P' in ASCII (with -a, a quoted 'P' would be PETSCII)
CH_D      = $44                 ; 'D'
CH_S      = $53                 ; 'S': the PD-SID's answer
CH_X      = $58                 ; 'X': the control's first byte
DUMMY     = $02                 ; a zero-page read: the U64's C64_PEEK(2) between steps
DONE_MARK = $a5                 ; done's value once both loops have run

misses    = $c000               ; detect rounds not answered 'S'
model     = $c001               ; the last $D41F
false_hits = $c002              ; control rounds answered 'S'
last_1e   = $c003               ; the last $D41E of a detect round
done      = $c004               ; $A5 when finished

; ---- BASIC stub: 10 SYS2061 ----
          * = $0801
          .word basic_end, 10
          .byte $9e
          .text "2061"
          .byte 0
basic_end .word 0

; start: clear the results, then 256 detect rounds and 256 control rounds, then back to
; BASIC. Interrupts are off during the rounds: the sequence runs at full C64 speed with
; nothing in between, and the timing below holds.
start     sei
          lda #0
          sta misses
          sta false_hits
          sta done

          ; detect rounds: X counts 256 (from 0, dex wraps it to 255 first)
          ldx #0
          ; the U64's sequence: 'P' to $1D, a dummy read, 'D' to $1E, a dummy read
_detect   lda #CH_P
          sta SID_ID1
          lda DUMMY
          lda #CH_D
          sta SID_ID2
          lda DUMMY
          lda SID_ID2           ; the answer, read 7 cycles after the 'D' write
          sta last_1e
          cmp #CH_S
          beq +
          inc misses
          ; the chip bit, as the U64's "Emulation Mode" item reads it
+         lda SID_ID3
          sta model
          lda #0                ; leave the config mode, as the U64 does
          sta SID_ID1
          jsr pause
          dex
          bne _detect

          ; control rounds: 'X' instead of 'P', so $1E must not answer 'S'
          ldx #0
_control  lda #CH_X
          sta SID_ID1
          lda DUMMY
          lda #CH_D
          sta SID_ID2
          lda DUMMY
          lda SID_ID2
          cmp #CH_S
          bne +
          inc false_hits
+         lda #0
          sta SID_ID1
          jsr pause
          dex
          bne _control

          ; done: the mark for REST, interrupts back on, and back to BASIC
          lda #DONE_MARK
          sta done
          cli
          rts

; pause: ~1300 cycles between rounds (256 x 5), so each starts after picosid has
; settled; clobbers Y, keeps X
pause     ldy #0
_wait     dey
          bne _wait
          rts
