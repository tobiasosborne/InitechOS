; A program whose MKDIR is refused by the disk (md-write-refused.sh). It says
; so if the call ever comes back.
bits 32
org 0x40100
        mov ah, 0x39
        mov edx, name
        int 0x21
        mov ah, 0x09
        mov edx, returned
        int 0x21
        mov ax, 0x4c00
        int 0x21
name:   db 'NEWDIR', 0
returned: db 'MKDIR-RETURNED', 13, 10, '$'
