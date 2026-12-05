; Pinex - multiboot2 32-bit stub + header
; GRUB enters 32-bit protected mode (paging off). This stub builds page
; tables (identity 0-1GiB, kernel at its higher-half VMA), enables PAE/LME,
; enters long mode and jumps to the 64-bit _start.

[BITS 32]

%define MB2_MAGIC      0x36d76289
%define MB2_HEADER     0xE85250D6
%define MB2_KERN_PHYS  0x200000
%define MB2_KERN_VMA   0xffffffff80000000
%define MB2_PHYSMAP    0xffff888000000000
%define MB2_PD_HI_IDX  510
%define MB2_PML4_PHYS  273                     ; (0xffff888000000000 >> 39) & 0x1FF

section .mb2
align 8
mb2_header:
    dd MB2_HEADER
    dd 0                        ; architecture: i386
    dd mb2_header_end - mb2_header
    dd 0 - (MB2_HEADER + 0 + (mb2_header_end - mb2_header))
    align 8
    dw 1                        ; information request
    dw 0
    dd 8 + 3 * 4
    dd 3                        ; modules
    dd 6                        ; memory map
    dd 14                       ; ACPI old RSDP
    dd 15                       ; ACPI new RSDP
    align 8
    dw 0                        ; end tag
    dw 0
    dd 8
mb2_header_end:

section .boot32
global boot32_start
extern _start

boot32_start:
    cli
    mov esi, eax                ; save magic
    mov edi, ebx                ; save mbi (physical)

    ; ---- identity map 0..1GiB (2MiB pages) ----
    mov eax, boot32_pdpt_lo
    or eax, 3
    mov [boot32_pml4 + 0 * 8], eax
    mov eax, boot32_pd_lo
    or eax, 3
    mov [boot32_pdpt_lo + 0 * 8], eax
    xor ecx, ecx
.iloop:
    mov eax, ecx
    shl eax, 21
    or eax, 0x83                ; present | rw | ps
    mov [boot32_pd_lo + ecx * 8], eax
    inc ecx
    cmp ecx, 512
    jb .iloop

    ; ---- higher-half kernel window 0xffffffff80000000 -> 0x200000 ----
    mov eax, boot32_pdpt_hi
    or eax, 3
    mov [boot32_pml4 + 511 * 8], eax
    mov eax, boot32_pd_hi
    or eax, 3
    mov [boot32_pdpt_hi + MB2_PD_HI_IDX * 8], eax
    xor ecx, ecx
.hloop:
    mov eax, MB2_KERN_PHYS
    mov edx, ecx
    shl edx, 21
    add eax, edx
    or eax, 0x83
    mov [boot32_pd_hi + ecx * 8], eax
    inc ecx
    cmp ecx, 512
    jb .hloop

    ; ---- physmap: 0xffff888000000000 (pml4[273]) -> phys 0, 1GiB pages ----
    mov eax, boot32_pdpt_phys
    or eax, 3
    mov [boot32_pml4 + MB2_PML4_PHYS * 8], eax
    xor ecx, ecx
.pload:
    mov eax, ecx
    mov edx, ecx
    shr edx, 2
    and eax, 3
    shl eax, 30
    or eax, 0x83
    mov [boot32_pdpt_phys + ecx * 8], eax
    mov [boot32_pdpt_phys + ecx * 8 + 4], edx
    inc ecx
    cmp ecx, 512
    jb .pload

    ; ---- enable PAE ----
    mov eax, cr4
    or eax, (1 << 5)
    mov cr4, eax

    ; ---- load CR3 ----
    mov eax, boot32_pml4
    mov cr3, eax

    ; ---- EFER.LME ----
    mov ecx, 0xC0000080
    rdmsr
    or eax, (1 << 8)
    wrmsr

    ; ---- enable paging ----
    mov eax, cr0
    or eax, (1 << 31)
    mov cr0, eax

    ; ---- load GDT, hand off mbi via esi, enter 64-bit mode ----
    lgdt [boot32_gdtr]
    mov esi, edi                ; mbi -> esi (-> rsi after mode switch)
    jmp 0x18:start64

[BITS 64]
start64:
    mov ax, 0x20
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov rsp, boot32_stack_top
    mov eax, MB2_MAGIC          ; tell _start we came from multiboot2
    jmp _start

section .boot32_data
global boot32_data_start
global boot32_data_end
boot32_data_start:
align 4096
boot32_pml4:
    times 512 dq 0
align 4096
boot32_pdpt_lo:
    times 512 dq 0
align 4096
boot32_pd_lo:
    times 512 dq 0
align 4096
boot32_pdpt_hi:
    times 512 dq 0
align 4096
boot32_pd_hi:
    times 512 dq 0
align 4096
boot32_pdpt_phys:
    times 512 dq 0

align 16
boot32_gdt:
    dq 0x0000000000000000
    dq 0x00cf9a000000ffff       ; 0x08 32-bit code
    dq 0x00cf92000000ffff       ; 0x10 32-bit data
    dq 0x00af9a000000ffff       ; 0x18 64-bit code
    dq 0x00af92000000ffff       ; 0x20 64-bit data
boot32_gdt_end:
boot32_gdtr:
    dw boot32_gdt_end - boot32_gdt - 1
    dd boot32_gdt

align 16
boot32_stack_bottom:
    times 16384 db 0
boot32_stack_top:
boot32_data_end:
