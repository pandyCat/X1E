; SPDX-License-Identifier: 0BSD
; X1E demo's original X1Ck loader for 2D FD0 system files.
    ORG $0000

FDC     EQU $0FF8
BUFFER  EQU $F000
WORK    EQU $E000

    di
    ld sp,0
    ld hl,0
    ld de,WORK
    ld bc,$1000
    ldir
    jp loader

    DISP WORK + $
loader:
    ld bc,FDC+4
    ld a,$80
    out (c),a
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
    ld bc,WORK+1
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
    ld bc,$1E00               ; Continue executing in upper RAM after switching.
    out (c),a
    ld hl,(entry)
    jp (hl)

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
    ld hl,display_registers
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

stop_drive:
    ld bc,FDC
    ld a,$D0
    out (c),a
    ld c,(FDC+4) & $FF
    xor a
    out (c),a
    ret

display_registers: db 113,80,90,$28,31,0,25,28,0,7
error_message: db "IPL DISK ERROR",0
destination: dw 0
entry: dw 0
remaining: dw 0
sector: dw 0
side: db 0
physical: db 0
    ENT
    ASSERT $ <= $1000
    defs $1000-$,0
