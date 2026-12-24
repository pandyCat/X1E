    ORG $2000

sample_start:
    di
    ld sp,$E000
    call show_pcg
    ld hl,message
    ld bc,$3000
.print:
    ld a,(hl)
    or a
    jr z,.beep
    out (c),a
    res 4,b
    set 5,b
    ld a,7
    out (c),a
    set 4,b
    inc bc
    inc hl
    jr .print

.beep:
    ; The channel A 1 kHz diagnostic from core_smoke, at lower volume.
    ld hl,settings
    ld d,4
.next:
    ld bc,$1C00
    ld a,(hl)
    inc hl
    out (c),a
    ld b,$1B
    ld a,(hl)
    inc hl
    out (c),a
    dec d
    jr nz,.next
    ld de,40000
.delay:
    dec de
    ld a,d
    or e
    jr nz,.delay
    ld bc,$1C00
    ld a,8
    out (c),a
    ld b,$1B
    xor a
    out (c),a
sample_halt:
    halt

show_pcg:
    call pcg_begin
    ld hl,glyphs
    xor a
.glyph:
    call pcg_load_glyph
    inc a
    jr nz,.glyph
    call pcg_end

    ld hl,column_labels
    ld bc,$3000+2*80+3
.columns:
    ld a,(hl)
    or a
    jr z,.chart
    out (c),a
    inc hl
    inc bc
    jr .columns

.chart:
    ld hl,$3000+4*80
    ld e,0
.row:
    ld b,h
    ld c,l
    ld a,e
    rrca
    rrca
    rrca
    rrca
    and $0F
    add a,'0'
    cp '9'+1
    jr c,.label
    add a,'A'-'9'-1
.label:
    out (c),a
    inc bc
    inc bc
    inc bc
    ld d,16
.tile:
    ld a,e
    out (c),a
    res 4,b
    ld a,$27
    out (c),a
    set 4,b
    inc bc
    inc bc
    inc e
    dec d
    jr nz,.tile
    ld bc,80
    add hl,bc
    ld a,e
    or a
    jr nz,.row
    ret

    INCLUDE "pcg-loader.inc"

column_labels:
    DB "0 1 2 3 4 5 6 7 8 9 A B C D E F",0
glyphs:
    INCBIN "sample.pcg.bin"

message:
    DB "X1E SAMPLE BOOT OK", "                      ", 0
settings:
    DB 0,125,1,0,7,$3E,8,8
