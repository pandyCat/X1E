    ORG $2000

PCG_BYTES EQU 24

sample_start:
    di
    ld sp,$E000
    call pcg_begin

    ; Set only the codes listed below. A bank entry starts at code * 24.
    ld ix,glyph_codes
    ld e,glyph_count
.load:
    ld a,(ix+0)
    ld l,a
    ld h,0
    ld b,h
    ld c,l
    add hl,hl
    add hl,bc               ; code * 3
    add hl,hl
    add hl,hl
    add hl,hl               ; code * 24
    ld bc,glyph_bank
    add hl,bc
    call pcg_load_glyph
    inc ix
    dec e
    jr nz,.load
    call pcg_end

    ld hl,title
    ld bc,$3000
.title:
    ld a,(hl)
    or a
    jr z,.labels
    out (c),a
    inc hl
    inc bc
    jr .title

.labels:
    ld hl,glyph_codes
    ld bc,$3000+2*80+4
    ld e,glyph_count
.label:
    ld a,(hl)
    rrca
    rrca
    rrca
    rrca
    call write_hex_digit
    inc bc
    ld a,(hl)
    call write_hex_digit
    inc bc
    inc bc
    inc bc
    inc hl
    dec e
    jr nz,.label

    ld hl,glyph_codes
    ld bc,$3000+3*80+4
    ld e,glyph_count
.show:
    ld a,(hl)
    out (c),a               ; Character code goes into text VRAM.
    res 4,b
    ld a,$27                ; Attribute bit 5 selects PCG, bits 0-2 enable B/R/G.
    out (c),a
    set 4,b
    inc bc
    inc bc
    inc bc
    inc bc
    inc hl
    dec e
    jr nz,.show
    halt

write_hex_digit:
    and $0F
    add a,'0'
    cp '9'+1
    jr c,.digit
    add a,'A'-'9'-1
.digit:
    out (c),a
    ret

title:
    DB "PCG INCBIN / SELECTED CHARACTERS",0
glyph_codes:
    DB $00,$7F,$80,$FF
glyph_count EQU $-glyph_codes

    INCLUDE "pcg-loader.inc"

glyph_bank:
    INCBIN "glyphs.pcg.bin"
    ASSERT $ - glyph_bank = 256*PCG_BYTES
