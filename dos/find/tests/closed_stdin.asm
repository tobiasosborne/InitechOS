; Test only (initech-2rkoj): a caller that has closed its standard input
; EXECs FIND, so the first file FIND opens takes handle 0 (DOS reuses the
; lowest free handle). The caller is an extended InitechMZ program, placed
; high, so that the fixed-base FIND.COM can load at 40100h; its header is
; the literal one of kernel/tests/programs/exec_high_fixture.asm. The tail
; is the FILECNT case of dos/find/tests/compat33/cases, whose stdout DOS
; 3.30 gives in expected/FILECNT.OUT. Exits with FIND's status, or 7 if
; the probe itself fails. Never installed on the product disk.
bits 32
org 0
db 'MZ'
dw ((file_end-$$) % 512), ((file_end-$$) + 511) / 512, 1, 4, 2058, 0xffff
dw 0,0,0,7,0,0x38,0,0x5849,0
dd 1,24,65536,32912,65536,4096
dd 8
align 16, db 0
module:
times 7 db 0xcc
start:
    mov edx, find_name - module  ; reloc site 8, as in the fixture
    call .base
.base:
    pop esi
    sub esi, .base - module
    lea eax, [esi + tail - module]
    mov [esi + params + 4 - module], eax
    mov eax, 0x3e00
    xor ebx, ebx
    int 0x21
    jc fail
    lea edx, [esi + find_name - module]
    lea ebx, [esi + params - module]
    mov eax, 0x4b00
    int 0x21
    jc fail
    mov eax, 0x4d00
    int 0x21
    mov ah, 0x4c
    int 0x21
fail:
    mov eax, 0x4c07
    int 0x21
find_name: db 'A:\FIND.COM',0
params: dd 0, 0, 0, 0
tail: db tail_end - tail - 2, ' /C /N "apple" words.txt other.txt absent.txt', 13
tail_end:
file_end:
