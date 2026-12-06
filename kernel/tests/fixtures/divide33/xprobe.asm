; EXEC probe: run C:DIVZ.COM (here A:DIVZ.COM) with AX=4B00h, then print the
; EXEC carry flag and AH=4Dh's AX (AH = termination type, AL = exit code).
bits 16
org 0x100
        mov sp, stack_top
        mov bx, (prog_end - $$ + 0x100 + 15) / 16
        mov ah, 0x4a
        int 0x21
        mov [blk_tail+2], cs
        mov [blk_fcb1+2], cs
        mov [blk_fcb2+2], cs
        mov dx, s_go
        mov ah, 9
        int 0x21
        mov dx, fname
        mov bx, blk
        mov ax, 0x4b00
        int 0x21
        mov bx, cs
        mov ds, bx
        mov es, bx
        cli
        mov ss, bx
        mov sp, stack_top
        sti
        sbb ax, ax
        mov [v_cf], ax
        mov ah, 0x4d
        int 0x21
        mov [v_4d], ax
        mov dx, s_cf
        call puts
        mov ax, [v_cf]
        call hex
        mov dx, s_4d
        call puts
        mov ax, [v_4d]
        call hex
        mov dx, s_end
        call puts
        mov ax, 0x4c00
        int 0x21
puts:   mov ah, 9
        int 0x21
        ret
hex:    mov cx, 4
.l:     rol ax, 4
        push ax
        push cx
        and al, 15
        add al, '0'
        cmp al, '9'
        jbe .p
        add al, 7
.p:     mov dl, al
        mov ah, 2
        int 0x21
        pop cx
        pop ax
        loop .l
        ret
fname:  db 'DIVZ.COM', 0
tail:   db 0, 13
fcb:    times 16 db 0
s_go:   db 'XPROBE EXEC', 13, 10, '$'
s_cf:   db 'XPROBE CF=$'
s_4d:   db ' 4D=$'
s_end:  db 13, 10, '$'
v_cf:   dw 0
v_4d:   dw 0
blk:    dw 0
blk_tail: dw tail, 0
blk_fcb1: dw fcb, 0
blk_fcb2: dw fcb, 0
        times 256 db 0
stack_top:
prog_end:
