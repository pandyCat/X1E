; Common 80x25 setup for the standalone IPL examples.
init_screen:
    ld bc,$1A02
    in a,(c)
    res 6,a
    out (c),a
    ld hl,crtc_registers
    ld d,0
.register:
    ld bc,$1800
    out (c),d
    inc c
    ld a,(hl)
    out (c),a
    inc hl
    inc d
    ld a,d
    cp 14
    jr nz,.register

    ld bc,$3000
.clear:
    ld a,' '
    out (c),a
    res 4,b
    ld a,7
    out (c),a
    set 4,b
    inc bc
    bit 3,b
    jr z,.clear
    ret

; HL: zero-terminated text, BC: text port ($3000 + row*80 + column).
; D: attribute, with B/R/G in bits 0/1/2 and inverse video in bit 3.
print_text:
    ld a,(hl)
    or a
    ret z
    out (c),a
    res 4,b
    out (c),d
    set 4,b
    inc bc
    inc hl
    jr print_text

crtc_registers:
    DB 113,80,90,$28,31,0,25,28,0,7,0,0,0,0
