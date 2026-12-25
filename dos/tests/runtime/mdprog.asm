; A program whose MKDIR is refused by the disk (md-write-refused.sh). It says
; so if the call ever comes back. With DELETE it deletes README.TXT instead.
bits 32
org 0x40100
%ifdef DELETE
        mov ah, 0x41
%else
        mov ah, 0x39
%endif
        mov edx, name
        int 0x21
        mov ah, 0x09
        mov edx, returned
        int 0x21
        mov ax, 0x4c00
        int 0x21
%ifdef DELETE
name:   db 'README.TXT', 0
%else
name:   db 'NEWDIR', 0
%endif
returned: db 'MKDIR-RETURNED', 13, 10, '$'
