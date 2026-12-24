    ORG $2000

sample_start:
    di
    ld sp,$E000
    call init_screen

    ; Map each plane directly to its B/R/G color bit and put color 0 behind text.
    ld bc,$1000
    ld a,$AA
    out (c),a
    ld b,$11
    ld a,$CC
    out (c),a
    ld b,$12
    ld a,$F0
    out (c),a
    ld b,$13
    ld a,$FE
    out (c),a

    ld bc,$3000
    ld hl,title
    ld d,7
    call print_text

    ; Eight raster lines per character row; paint three rows starting at row 4.
    ld hl,4*80
    call draw_band
    ld hl,5*80
    call draw_band
    ld hl,6*80
    call draw_band
    halt

draw_band:
    ld a,8
.raster:
    push af
    push hl
    ld d,1                  ; B/R/G color index from 1 to 7
.color:
    ld e,8                  ; Eight bytes wide, one bit per pixel
.byte:
    call write_pixels
    inc hl
    dec e
    jr nz,.byte
    inc d
    ld a,d
    cp 8
    jr nz,.color
    pop hl
    ; Consecutive raster lines within a character row are $800 ports apart.
    ld a,h
    add a,8
    ld h,a
    pop af
    dec a
    jr nz,.raster
    ret

; HL holds the plane offset; fill eight pixels with color D.
write_pixels:
    ld b,h
    ld c,l
    set 6,b                 ; $4000: blue plane
    xor a
    bit 0,d
    jr z,.blue
    dec a
.blue:
    out (c),a
    res 6,b
    set 7,b                 ; $8000: red plane
    xor a
    bit 1,d
    jr z,.red
    dec a
.red:
    out (c),a
    set 6,b                 ; $C000: green plane
    xor a
    bit 2,d
    jr z,.green
    dec a
.green:
    out (c),a
    ret

title: DB "GRAPHICS VRAM / 3 PLANES",0

    INCLUDE "screen.inc"
