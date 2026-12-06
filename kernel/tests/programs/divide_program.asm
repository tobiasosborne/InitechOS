; Divide-fault smoke programs (initech-ui9gw); flat ABI, ADR-0003 DEC-04a.
; Default build: prints BEFORE and divides 5 by 0 with no INT 0 handler of
; its own; it would print AFTER and exit 7 if control ever came back
; (kernel/tests/fixtures/divide33/divz.asm is the real DOS 3.30 twin).
; -DHOOK: saves INT 0 (AH=35h), sets its own handler (AH=25h), divides by 0;
; the handler prints HOOKED, puts the saved vector back and exits 3, as a
; runtime library that catches divide errors does.
; -DPIC: the default program declared position-independent (kernel README,
; the INITECHP preamble), so that it can run as a nested EXEC child.
; -DXPROBE: runs \DIVP.COM (the -DPIC build) by AH=4Bh and prints the EXEC
; carry and AH=4Dh's AX, as divide33/xprobe.asm does (initech-gct80).
bits 32
%ifdef XPROBE
org 0x40100
    mov eax,0x0900
    mov edx,s_go
    int 0x21
    mov eax,0x4b00
    xor ebx,ebx
    mov edx,child
    int 0x21
    sbb eax,eax
    mov [v_cf],ax
    mov eax,0x4d00
    int 0x21
    mov [v_4d],ax
    mov eax,0x0900
    mov edx,s_cf
    int 0x21
    mov ax,[v_cf]
    call hex
    mov eax,0x0900
    mov edx,s_4d
    int 0x21
    mov ax,[v_4d]
    call hex
    mov eax,0x0900
    mov edx,s_end
    int 0x21
    mov eax,0x4c00
    int 0x21
hex:
    mov ecx,4
.l: rol ax,4
    push eax
    push ecx
    and al,15
    add al,'0'
    cmp al,'9'
    jbe .p
    add al,7
.p: mov dl,al
    mov ah,2
    int 0x21
    pop ecx
    pop eax
    loop .l
    ret
child:  db '\DIVP.COM',0
s_go:   db 'XPROBE EXEC',13,10,'$'
s_cf:   db 'XPROBE CF=$'
s_4d:   db ' 4D=$'
s_end:  db 13,10,'$'
v_cf:   dw 0
v_4d:   dw 0
%else
%ifdef PIC
org 0
    jmp short pic_code
    db 'INITECHP',1,16,1,0,0,0
pic_code:
    call .base
.base:
    pop ebp
    sub ebp,.base
%define REL(x) ebp+x
%else
org 0x40100
%define REL(x) x
%endif
%ifdef HOOK
    mov eax,0x3500
    int 0x21
    mov [saved],ebx
    mov eax,0x2500
    mov edx,handler
    int 0x21
%endif
    mov eax,0x0900
    lea edx,[REL(before)]
    int 0x21
    mov eax,5
    xor bl,bl
    div bl
    mov eax,0x0900
    lea edx,[REL(after)]
    int 0x21
    mov eax,0x4c07
    int 0x21
%ifdef HOOK
handler:
    mov eax,0x0900
    mov edx,hooked
    int 0x21
    mov eax,0x2500
    mov edx,[saved]
    int 0x21
    mov eax,0x4c03
    int 0x21
hooked: db 'HOOKED',13,10,'$'
saved:  dd 0
%endif
before: db 'BEFORE',13,10,'$'
after:  db 'AFTER',13,10,'$'
%endif
