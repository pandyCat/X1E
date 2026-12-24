    ORG $2000

sample_start:
    di
    ld sp,$E000
    call init_screen

    ld bc,$3000
    ld hl,title
    ld d,7
    call print_text
    ld bc,$3000 + 2*80
    ld hl,legend
    ld d,7
    call print_text

    ; AY register 7 bit 6 selects input for port A. Gate tone and noise off.
    ld bc,$1C00
    ld a,7
    out (c),a
    ld b,$1B
    ld a,$3F
    out (c),a

poll_joystick:
    ld bc,$1C00
    ld a,14                 ; AY I/O port A (joystick 1)
    out (c),a
    ld b,$1B
    in a,(c)
    cpl                     ; The hardware input is active low.
    ld d,a

    ld bc,$3000 + 3*80
    ld e,4
.direction:
    call show_bit
    dec e
    jr nz,.direction
    srl d                   ; Skip unused bit 4.
    call show_bit           ; Bit 5: trigger 1 (B on an XInput pad).
    call show_bit           ; Bit 6: trigger 2 (A on an XInput pad).
    jr poll_joystick

show_bit:
    ld a,'-'
    srl d
    jr nc,.write
    ld a,'*'
.write:
    out (c),a
    inc bc
    ret

title:  DB "JOYSTICK 1 / AY PORT A",0
legend: DB "UDLRBA",0

    INCLUDE "screen.inc"
