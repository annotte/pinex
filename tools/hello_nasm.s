bits 64
global _start

section .text
_start:
    mov eax, 3          ; SYS_WRITE
    mov edi, 1          ; stdout
    lea rsi, [rel msg]
    mov edx, 17         ; len
    int 0x80

    mov eax, 0          ; SYS_EXIT
    mov edi, 42         ; exit code
    int 0x80

section .rodata
msg: db "Hi from ring 3!", 10
