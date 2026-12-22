; idtest: the identify on the board (docs/config-protocol.md). Results in $c000-$c1ff, which
; the PC fetches over the U64's REST API (/v1/machine:readmem). $c1ff = $5a when done.
;
;   $c000-$c002  "PICOSID" to $d41d, then $d41d-$d41f read at once (core 0 may not have
;                seen the string yet: may read the bus value, 'D')
;   $c003-$c005  the same, then polled: $d41d-$d41f once $d41d = 'P' and $d41e = '6'/'8'
;   $c006/$c007  the poll's count (16-bit: the reads of $d41d that missed before the answer,
;                0 = the first read had it; $ffff = not found)
;   $c008-$c00a  after a write of $11 to $d400 and ~1 ms: $d41d-$d41f (the bus value, $11)
;   $c00b        the PD-SID's detect: 'P' to $d41d, 'D' to $d41e, $d41d at once (the bus
;                value 'D', never 'S': picosid answers that detect on $d41e, see pdtest)
;   $c00c        the same after ~1 ms
;   $c00d        the same right after a picosid identify (its answer is up, then the write)
;
; Build: 64tass -C -a -o idtest.prg idtest.asm

SID_BASE  = $d400               ; voice 1 frequency low: the first SID register
SID_LAST  = $18                 ; the last write register ($D418)
SID_ID1   = $d41d               ; register $1D: "PICOSID" in; 'P' out once identified
SID_ID2   = $d41e               ; register $1E: the model out ('6'/'8')
SID_ID3   = $d41f               ; register $1F: the protocol version out
CH_P      = $50                 ; 'P' in ASCII (with -a, a quoted 'P' is PETSCII $d0)
CH_D      = $44                 ; 'D' in ASCII
CH_6      = $36                 ; '6' in ASCII
CH_8      = $38                 ; '8' in ASCII
ID_LENGTH = 7                   ; "PICOSID": the bytes in id_string
BUS_TEST  = $11                 ; the byte written to $D400 to take the answer away
DONE_MARK = $5a                 ; results+$1ff once every test has run

results = $c000                 ; the results (above), $c000-$c1ff; read over REST

; The BASIC line "10 SYS 2061": SYS jumps to start ($080D).
        * = $0801
        .word basic_end, 10             ; 10 SYS 2061
        .byte $9e
        .text "2061"
        .byte 0
basic_end
        .word 0                         ; no next line: the end of the program

; start: interrupts off, the SID cleared, then the tests in turn; stops in a loop at the
; end (reset to leave). Interrupts stay off so nothing comes between a write and its reads.
start
        sei
        ; not done yet; all SID registers to zero
        lda #0
        sta results+$1ff
        ldx #SID_LAST
-       sta SID_BASE,x
        dex
        bpl -

; at once: the identify, then the answer read without waiting for it
        jsr send_id
        lda SID_ID1
        sta results+0
        lda SID_ID2
        sta results+1
        lda SID_ID3
        sta results+2
        jsr wait_1ms

; polled: the identify again, then the answer once the poll has seen it, and the count
        jsr send_id
        jsr poll_id
        lda SID_ID1
        sta results+3
        lda SID_ID2
        sta results+4
        lda SID_ID3
        sta results+5
        lda poll_count
        sta results+6
        lda poll_count+1
        sta results+7

; a write takes the answer away: all three then read the bus value, the byte written
        lda #BUS_TEST
        sta SID_BASE
        jsr wait_1ms
        lda SID_ID1
        sta results+8
        lda SID_ID2
        sta results+9
        lda SID_ID3
        sta results+10

; the PD-SID's detect: $D41D must read the bus value ('D'), never 'S'; picosid's answer to
; that detect is on $D41E (pdtest), so this checks that $D41D stays out of it
        jsr wait_1ms
        lda #CH_P
        sta SID_ID1
        lda #CH_D
        sta SID_ID2
        lda SID_ID1
        sta results+11
        ; again ~1 ms later
        jsr wait_1ms
        lda SID_ID1
        sta results+12
        ; and with a picosid answer up first: the 'P' write must end it
        jsr send_id
        jsr poll_id
        lda #CH_P
        sta SID_ID1
        lda #CH_D
        sta SID_ID2
        lda SID_ID1
        sta results+13

        ; done: the mark for the PC, then wait here
        lda #DONE_MARK
        sta results+$1ff
        jmp *

; send_id: "PICOSID" to $d41d (upper case: the same in ASCII and PETSCII). Clobbers A, X.
send_id
        ldx #0
_send_byte
        lda id_string,x
        sta SID_ID1
        inx
        cpx #ID_LENGTH
        bne _send_byte
        rts

id_string                       ; "PICOSID" in ASCII, 7 bytes
        .byte $50, $49, $43, $4f, $53, $49, $44

; poll_id: read until $d41d = 'P' and $d41e = '6' or '8', at most 65536 times (~1.2 s with
; no board, 18 cycles a miss). Out: poll_count = the reads that missed (0 = the first read
; had it), $ffff = not found. Clobbers A.
poll_id
        lda #0
        sta poll_count
        sta poll_count+1
_read   lda SID_ID1
        cmp #CH_P
        bne _next
        lda SID_ID2
        cmp #CH_6
        beq _found
        cmp #CH_8
        beq _found
        ; a miss: count it (16 bits); the count wrapping to 0 means 65536 misses
_next   inc poll_count
        bne _read
        inc poll_count+1
        bne _read
        lda #$ff
        sta poll_count
        sta poll_count+1
_found  rts

poll_count                      ; written by poll_id (16 bits)
        .word 0

; wait_1ms: about 1000 cycles (200 x 5). Clobbers X.
wait_1ms
        ldx #200
-       dex
        bne -
        rts
