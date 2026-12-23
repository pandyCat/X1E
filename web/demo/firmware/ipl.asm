; SPDX-License-Identifier: 0BSD
; X1E's X1Ck loader for 2D system disks and cassette system files.
    ORG $0000

FDC     EQU $0FF8
BUFFER          EQU $FE00
destination     EQU $FF00
entry           EQU $FF02
remaining       EQU $FF04
sector          EQU $FF06
side            EQU $FF08
drive           EQU $FF09
physical        EQU $FF0A
tape_checksum   EQU $FF0B
HANDOFF         EQU $FF10

    di
    ld sp,0

loader:
    ld hl,display80
    call init_display          ; Establish a raster for guests that use the IPL's CRTC setup.
    xor a
    call select_drive
    jr z,disk_boot
    ld bc,$1900
    ld a,$EB                   ; Ask the sub-CPU if a cassette is inserted.
    out (c),a
    in a,(c)
    bit 1,a
    jp nz,tape_boot
    ld a,1
    call select_drive
    jp nz,failed
disk_boot:
    ld bc,FDC+4
    inc c
    in a,(c)                  ; Select double density.
    ld c,FDC & $FF
    ld a,$08
    out (c),a                 ; Restore cylinder zero.
    call wait_idle
    and $90
    jp nz,failed
    ld hl,0
    call read_sector
    call validate_header
    ld hl,(BUFFER+$1E)
    ld a,h
    or l
    jp z,failed
    ld (sector),hl

.load:
    ld hl,(sector)
    call read_sector
    ld hl,(sector)
    inc hl
    ld (sector),hl
    ld bc,(remaining)
    ld a,b
    or a
    jr z,.copy
    ld bc,256
.copy:
    ld hl,(remaining)
    or a
    sbc hl,bc
    ld (remaining),hl
    ld hl,BUFFER
    ld de,(destination)
    ldir
    ld (destination),de
    ld hl,(remaining)
    ld a,h
    or l
    jr nz,.load

    call stop_drive
run_program:
    ; Keep the loader in ROM so the boot program can occupy RAM up to the sector buffer.
    ld hl,unmap_ipl
    ld de,HANDOFF
    ld bc,unmap_end-unmap_ipl
    ldir
    ld hl,(entry)
    ld bc,$1E00
    jp HANDOFF
unmap_ipl:
    out (c),a
    jp (hl)
unmap_end:

select_drive:
    ld (drive),a
    or $80
    ld bc,FDC+4
    out (c),a
    ld c,FDC & $FF
    in a,(c)
    bit 7,a
    ret

validate_header:
    ld a,(BUFFER)
    cp 1
    jp nz,failed
    ld hl,(BUFFER+$12)
    ld (remaining),hl
    ld a,h
    or l
    jp z,failed
    ld de,(BUFFER+$14)
    ld (destination),de
    add hl,de
    jp c,failed
    ld bc,BUFFER+1
    or a
    sbc hl,bc
    jp nc,failed
    add hl,bc
    ld de,(BUFFER+$16)
    or a
    sbc hl,de
    jp c,failed
    jp z,failed
    ld hl,(BUFFER+$14)
    or a
    sbc hl,de
    jp c,.entry_ok
    jp nz,failed
.entry_ok:
    ld (entry),de
    ret

; HL is the zero-based logical sector. Return 256 bytes in BUFFER.
read_sector:
    ld de,1280
    or a
    sbc hl,de
    jp nc,failed
    add hl,de
    ld a,l
    and $0F
    inc a
    ld (physical),a
    ld a,l
    and $10
    ld (side),a
    REPT 5
      srl h
      rr l
    ENDR
    ld bc,FDC+4
    ld d,a
    ld a,(drive)
    or d
    or $80
    out (c),a
    ld c,(FDC+1) & $FF
    in a,(c)
    cp l
    jr z,.at_cylinder
    ld c,(FDC+3) & $FF
    out (c),l
    ld c,FDC & $FF
    ld a,$18
    out (c),a
    call wait_idle
    and $90
    jp nz,failed
.at_cylinder:
    ld c,(FDC+2) & $FF
    ld a,(physical)
    out (c),a
    ld c,FDC & $FF
    ld a,(side)
    rrca
    or $82
    out (c),a
    ld hl,BUFFER
.next:
    ld de,0
.poll:
    in a,(c)
    bit 1,a
    jr nz,.read
    bit 0,a
    jp z,failed
    dec de
    ld a,d
    or e
    jr nz,.poll
    jp failed
.read:
    ld c,(FDC+3) & $FF
    in a,(c)
    ld (hl),a
    inc l
    ld c,FDC & $FF
    jr nz,.next
    call wait_idle
    and $BC
    jp nz,failed
    ret

wait_idle:
    ld de,0
.poll:
    in a,(c)
    bit 0,a
    ret z
    dec de
    ld a,d
    or e
    jr nz,.poll
    ; Fall through on timeout.
failed:
    call stop_drive
    ld a,1
    call cassette_command
    ld hl,error_message
    ld bc,$3000
.message:
    ld a,(hl)
    or a
    jr z,.halt
    out (c),a
    res 4,b
    ld a,7
    out (c),a
    set 4,b
    inc bc
    inc hl
    jr .message
.halt:
    halt

init_display:
    ld bc,$1800
    xor a
.register:
    out (c),a
    inc c
    ld d,(hl)
    out (c),d
    inc hl
    dec c
    inc a
    cp 10
    jr nz,.register
    ret

stop_drive:
    ld bc,FDC
    ld a,$D0
    out (c),a
    ld c,(FDC+4) & $FF
    xor a
    out (c),a
    ret

    INCLUDE "cassette.asm"

display80: db 113,80,90,$28,31,0,25,28,0,7
error_message: db "IPL MEDIA ERROR",0
    ASSERT $ <= $1000
    defs $1000-$,0
