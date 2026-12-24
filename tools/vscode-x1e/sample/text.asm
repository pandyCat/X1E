    ORG $2000

sample_start:
    di
    ld sp,$E000
    call init_screen

    ld bc,$3000
    ld hl,title
    ld d,7
    call print_text

    ; The two VRAM writes use the same cell offset, with separate ports.
    ld bc,$3000 + 2*80 + 4
    ld hl,blue_line
    ld d,1
    call print_text

    ld bc,$3000 + 3*80 + 4
    ld hl,yellow_line
    ld d,6
    call print_text

    ld bc,$3000 + 4*80 + 4
    ld hl,inverse_line
    ld d,7 | 8
    call print_text
    halt

title:        DB "TEXT VRAM / ATTRIBUTES",0
blue_line:    DB "BLUE TEXT",0
yellow_line:  DB "YELLOW TEXT",0
inverse_line: DB "INVERSE VIDEO",0

    INCLUDE "screen.inc"
