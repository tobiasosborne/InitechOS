; Divide-fault smoke programs (initech-ui9gw); flat ABI, ADR-0003 DEC-04a.
; Default build: prints BEFORE and divides 5 by 0 with no INT 0 handler of
; its own; it would print AFTER and exit 7 if control ever came back
; (kernel/tests/fixtures/divide33/divz.asm is the real DOS 3.30 twin).
; -DHOOK: saves INT 0 (AH=35h), sets its own handler (AH=25h), divides by 0;
; the handler prints HOOKED, puts the saved vector back and exits 3, as a
; runtime library that catches divide errors does.
bits 32
org 0x40100
%ifdef HOOK
    mov eax,0x3500
    int 0x21
    mov [saved],ebx
    mov eax,0x2500
    mov edx,handler
    int 0x21
%endif
    mov eax,0x0900
    mov edx,before
    int 0x21
    mov eax,5
    xor bl,bl
    div bl
    mov eax,0x0900
    mov edx,after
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
