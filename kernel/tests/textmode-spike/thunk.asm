; Intel 80386 PRM 10.4, 14.5. IRQs stay masked on the existing PM PIC
; vectors while INT 10h uses the original IVT and BDA. The BIOS never gets
; control of PIT/keyboard/mouse IRQs. Like kernel/rtc.c, keep NMI disabled.
; IO.SYS's 0:1000 font stash ends at 2000. This probe uses 2000 for its
; trampoline, 3000 for the custom strike and 6000..7000 for the BIOS stack.
bits 32
section .text
global spike_video

%define LOW(label) (0x2000 + label - trampoline)
%define FONT 0x3000

; uint32_t spike_video(int text, unsigned dac_bits)
spike_video:
    pushfd
    cli
    pushad
    cld
    mov esi, trampoline
    mov edi, LOW(trampoline)
    mov ecx, trampoline_end - trampoline
    rep movsb

    mov al, [esp + 40]
    mov [LOW(text)], al
    mov al, [esp + 44]
    mov [LOW(dac_bits)], al
    mov [LOW(saved_esp)], esp
    mov eax, cr0
    mov [LOW(saved_cr0)], eax
    sgdt [LOW(saved_gdt)]
    sidt [LOW(saved_idt)]

    in al, 0x21
    mov [LOW(master_mask)], al
    in al, 0xa1
    mov [LOW(slave_mask)], al
    mov al, 0xff
    out 0x21, al
    out 0xa1, al
    mov al, 0x8a
    out 0x70, al

    lgdt [LOW(gdt_ptr)]
    jmp word 0x18:LOW(pm16)

.resume:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, [LOW(saved_esp)]
    lgdt [LOW(saved_gdt)]
    lidt [LOW(saved_idt)]

    mov al, [LOW(slave_mask)]
    out 0xa1, al
    mov al, [LOW(master_mask)]
    out 0x21, al
    mov eax, [LOW(reply)]
    mov [esp + 28], eax
    popad
    popfd
    ret

trampoline:
bits 16
pm16:
    mov ax, 0x20
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x7000
    mov eax, cr0
    and al, 0xfe
    mov cr0, eax
    jmp 0:LOW(real)
real:
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    o32 lidt [LOW(ivt)]
    cmp byte [LOW(text)], 0
    je .graphics

    ; CHIPS VGA BIOS OEM Reference, INT 10h 00h, 01h, 0Fh and 1110h.
    mov ax, 0x0003
    int 0x10
    push cs
    pop es
    mov bp, FONT
    mov ax, 0x1110
    mov bx, 0x1000
    mov cx, 256
    xor dx, dx
    int 0x10
    ; Keep RFB's repeat-frame capture stable.
    mov ax, 0x0100
    mov cx, 0x2000
    int 0x10
    mov ah, 0x0f
    int 0x10
    jmp .return

.graphics:
    ; VBE 2.0 functions 02h/03h/08h. Match the indexed IO.SYS boot path.
    mov ax, 0x4f02
    mov bx, 0x4101
    int 0x10
    cmp ax, 0x004f
    jne .return
    cmp byte [cs:LOW(dac_bits)], 8
    jne .query
    mov ax, 0x4f08
    mov bx, 0x0800
    int 0x10
    cmp ax, 0x004f
    jne .return
    cmp bh, 8
    jne .return
.query:
    mov ax, 0x4f03
    int 0x10
    mov [cs:LOW(reply) + 2], bx
.return:
    cli
    mov [cs:LOW(reply)], ax
    mov eax, [cs:LOW(saved_cr0)]
    mov cr0, eax
    jmp dword 0x08:spike_video.resume

align 8
gdt:
    dq 0, 0x00cf9a000000ffff, 0x00cf92000000ffff
    dq 0x00009a000000ffff, 0x000092000000ffff
gdt_ptr: dw gdt_ptr - gdt - 1
         dd LOW(gdt)
ivt:     dw 0x3ff
         dd 0
saved_gdt: times 6 db 0
saved_idt: times 6 db 0
saved_cr0: dd 0
saved_esp: dd 0
reply: dd 0
master_mask: db 0
slave_mask: db 0
text: db 0
dac_bits: db 0
trampoline_end:

section .note.GNU-stack noalloc noexec nowrite progbits
