; Divide by zero with no INT 0 handler of its own: real DOS 3.30 ground truth
; for the default divide-overflow handler. Prints BEFORE, divides 5 by 0,
; and would print AFTER and exit with code 7 if control ever came back.
bits 16
org 0x100
        mov dx, s_before
        mov ah, 9
        int 0x21
        mov ax, 5
        xor bl, bl
        div bl
        mov dx, s_after
        mov ah, 9
        int 0x21
        mov ax, 0x4c07
        int 0x21
s_before: db 'BEFORE', 13, 10, '$'
s_after:  db 'AFTER', 13, 10, '$'
