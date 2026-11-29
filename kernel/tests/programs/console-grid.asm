; 25 rows of CP437 B3h, with a solid block at the foot of the next column.
; Paint through the documented INT 21h AH=FBh page interface.
bits 32
org 0x40100

    mov eax,0xfb01
    mov edx,page
    int 0x21
    jc exit
    mov eax,0x0900
    mov edx,ready
    int 0x21
    mov eax,0x0700
    int 0x21
exit:
    mov eax,0x4c01
    int 0x21

ready: db 'CONSOLE-GRID-READY$'
page:
%rep 24
    db 0xb3,7
    times 79 dw 0x0720
%endrep
    db 0xb3,7,0xdb,7
    times 78 dw 0x0720
    db 24,2
