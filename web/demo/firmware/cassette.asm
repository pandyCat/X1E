; SPDX-License-Identifier: 0BSD
; Tape framing and pulse timing reference: Meister's CC0 X1 compatible ROM
; (https://github.com/meister68k/X1_compatible_rom). Blocks use a leader,
; a sync mark, nine-bit bytes and a big-endian count of set data bits.

tape_boot:
    ld a,2
    call cassette_command
    ld bc,$1A01
    ld e,40
    call cassette_mark
    ld hl,BUFFER
    ld ix,32
    call cassette_block
    call validate_header

    ld bc,$1A01
    ld e,20
    call cassette_mark
    ld hl,(destination)
    ld ix,(remaining)
    call cassette_block
    ld a,1
    call cassette_command
    ; Cassette programs may rely on the IPL's 40-column display at handoff.
    ld hl,display40
    call init_display
    ld bc,$1A02
    ld a,$40
    out (c),a
    jp run_program

cassette_command:
    ld bc,$1900
    ld d,$E9
    out (c),d
    out (c),a
    ret

; Find at least 255 consecutive leader pulses, then read E short and E+1 long pulses.
cassette_mark:
.restart:
    ld d,255
.leader:
    call cassette_bit
    jr z,.restart
    dec d
    jr nz,.leader
.more:
    call cassette_bit
    jr nz,.more
    push de
    dec e
.short:
    call cassette_bit
    jp nz,failed
    dec e
    jr nz,.short
    pop de
    inc e
.long:
    call cassette_bit
    jp z,failed
    dec e
    jr nz,.long
    ret

; Read IX bytes into HL. Accumulate the checksum while receiving the data,
; since guest RAM below $8000 is still hidden by the IPL on reads.
cassette_block:
    exx
    ld hl,0
    exx
.data:
    call cassette_byte
    ld (hl),a
    inc hl
    dec ix
    ld a,ixh
    or ixl
    jr nz,.data
    exx
    ld (tape_checksum),hl
    exx
    call cassette_byte
    ld hl,tape_checksum+1
    cp (hl)
    jp nz,failed
    call cassette_byte
    dec hl
    cp (hl)
    jp nz,failed
    ret

cassette_byte:
    call cassette_bit
    jp z,failed                ; The start pulse is long.
    ld de,$0800
.bit:
    call cassette_bit
    jr z,.pack
    exx
    inc hl
    exx
.pack:
    rrca
    rrca
    rl e
    dec d
    jr nz,.bit
    ld a,e
    ret

cassette_bit:
.low:
    in a,(c)
    bit 0,a
    jp z,failed                ; Active-low break at end of tape.
    bit 1,a
    jr nz,.low
.rising:
    in a,(c)
    bit 0,a
    jp z,failed
    bit 1,a
    jr z,.rising
    ; Sample between the short and long high-pulse widths at 4 MHz.
    ld a,34                    ; The X1Ck adds a wait state to each IPL opcode fetch.
.delay:
    dec a
    jr nz,.delay
    in a,(c)
    and 2
    ret

display40: db 55,40,45,$34,31,2,25,28,0,7
