; Pinex - The entry point to the core
[BITS 64]
global _start
extern kernel_main
extern __bss_start
extern __bss_end
extern g_boot_proto
extern g_mb2_mbi

section .text

_start:
    cld
    ; Detect multiboot2: entered from boot32 stub with eax = 0x36d76289,
    ; rsi = physical mbi. Limine calls _start directly (registers undefined).
    xor r9, r9
    cmp eax, 0x36d76289
    jne .not_mb2
    mov r9, rsi
.not_mb2:

    mov rdi, __bss_start
    mov rcx, __bss_end
    sub rcx, rdi
    test rcx, rcx
    jz .bss_done
    xor rax, rax
    rep stosb

.bss_done:
    mov rsp, stack_top

    mov qword [g_boot_proto], 0
    test r9, r9
    jz .no_mb2
    mov qword [g_boot_proto], 1
    mov qword [g_mb2_mbi], r9
.no_mb2:

    call kernel_main

.hang:
    cli
    hlt
    jmp .hang

section .bss
align 16
stack_bottom:
    resb 65536
stack_top:
