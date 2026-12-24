; X1Ck / X1 turbo model 30 startup PCG loader in the standard 8x8 mode.
; Call pcg_begin once, call pcg_load_glyph for each desired character,
; then call pcg_end to restore the 80x25 text area and clear it.

pcg_begin:
    ; 80-column clock, 114 character periods per scanline (~255 Z80 cycles).
    ld bc,$1A02
    in a,(c)
    res 6,a
    out (c),a
    ld hl,pcg_crtc
    ld d,0
.crtc:
    ld bc,$1800
    out (c),d
    inc c
    ld a,(hl)
    out (c),a
    inc hl
    inc d
    ld a,d
    cp 14
    jr nz,.crtc
    ret

; A = character code. HL = eight B/R/G raster triples (24 bytes).
; Returns A unchanged and HL advanced by 24, clobbers BC and D.
pcg_load_glyph:
    ; R6 is 1 during upload. Blanking starts at row 1, raster 0.
    ; Fill the CRTC's entire 114-period row, including horizontal blanking.
    push af
    ld bc,$3000+80
    ld d,114
.fill:
    out (c),a
    inc c
    dec d
    jr nz,.fill
    ld bc,$1A01
.visible:
    in a,(c)
    bit 7,a
    jr z,.visible
.blank:
    in a,(c)
    bit 7,a
    jr nz,.blank

    ; Blanking starts on raster 0. Write all three planes inside each line.
    ld c,0
    DUP 8
        ld b,$15
        ld a,(hl)
        inc hl
        out (c),a
        ld b,$16
        ld a,(hl)
        inc hl
        out (c),a
        ld b,$17
        ld a,(hl)
        inc hl
        out (c),a
        ; 96 cycles for the writes + 158 cycles here = 254 per raster.
        ld a,9
        DUP 8
            dec a
            jr nz,$+2
        EDUP
        dec a
        jr nz,$+2
        nop
        nop
        nop
    EDUP
    pop af
    ret

pcg_end:
    ld bc,$1800
    ld a,6
    out (c),a
    inc c
    ld a,25
    out (c),a
    ld bc,$3000
.cell:
    ld a,' '
    out (c),a
    res 4,b
    ld a,7
    out (c),a
    set 4,b
    inc bc
    bit 3,b
    jr z,.cell
    ret

pcg_crtc:
    DB 113,80,90,$28,31,0,1,28,0,7,0,0,0,0
