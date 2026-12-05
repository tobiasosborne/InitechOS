; READ probe: open C:\AUDIT.TXT, read 512 bytes, print CF and AX of the read,
; then AH=59h AX/BH/BL/CH. Real DOS 3.30 ground truth for INT 24h Fail.
bits 16
org 0x100
        mov dx, fname
        mov ax, 0x3d00
        int 0x21
        jc openerr
        mov [handle], ax
        mov bx, ax
        mov dx, buf
        mov cx, 512
        mov ah, 0x3f
        int 0x21
        mov [v_ax], ax
        sbb ax, ax
        mov [v_cf], ax
        mov ah, 0x59
        xor bx, bx
        int 0x21
        mov [e_ax], ax
        mov [e_bx], bx
        mov [e_cx], cx
        mov dx, s_cf
        call puts
        mov ax, [v_cf]
        call hex
        mov dx, s_ax
        call puts
        mov ax, [v_ax]
        call hex
        mov dx, s_59
        call puts
        mov ax, [e_ax]
        call hex
        mov dx, s_bx
        call puts
        mov ax, [e_bx]
        call hex
        mov dx, s_cx
        call puts
        mov ax, [e_cx]
        call hex
        mov dx, s_end
        call puts
        mov ax, 0x4c00
        int 0x21
openerr:
        mov dx, s_open
        call puts
        mov ax, 0x4c01
        int 0x21
puts:   mov ah, 9
        int 0x21
        ret
hex:    mov cx, 4
.l:     rol ax, 4
        push ax
        and al, 15
        add al, '0'
        cmp al, '9'
        jbe .d
        add al, 7
.d:     mov dl, al
        mov ah, 2
        int 0x21
        pop ax
        loop .l
        ret
fname   db 'C:\AUDIT.TXT', 0
s_cf    db 'PROBE CF=$'
s_ax    db ' AX=$'
s_59    db ' EXT=$'
s_bx    db ' BX=$'
s_cx    db ' CX=$'
s_end   db 13, 10, 'PROBE-DONE', 13, 10, '$'
s_open  db 'PROBE OPEN FAILED', 13, 10, '$'
handle  dw 0
v_ax     dw 0
v_cf     dw 0
e_ax    dw 0
e_bx    dw 0
e_cx    dw 0
buf     times 512 db 0
