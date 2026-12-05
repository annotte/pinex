; Minimal ELF64: prints "Hi from ring 3!" and exits(42)
bits 64

ehdr:
    db 0x7f, "ELF"           ; magic
    db 2                     ; 64-bit
    db 1                     ; little endian
    db 1                     ; EI_VERSION
    db 0                     ; OS/ABI: System V
    db 0                     ; ABI version
    times 7 db 0             ; padding
    dw 2                     ; ET_EXEC
    dw 0x3e                  ; x86_64
    dd 1                     ; version
    dq _start                ; entry point
    dq phdr - ehdr           ; phoff
    dq 0                     ; shoff
    dd 0                     ; flags
    dw ehdrsz                ; ehsize
    dw phdrsz                ; phentsize
    dw 1                     ; phnum
    dw 0                     ; shentsize
    dw 0                     ; shnum
    dw 0                     ; shstrndx
ehdrsz equ $ - ehdr

phdr:
    dd 1                     ; PT_LOAD
    dd 7                     ; flags: RWX
    dq 0                     ; offset (from file start)
    dq ehdr                  ; vaddr (load at address of ehdr)
    dq ehdr                  ; paddr
    dq filesz                ; filesz
    dq filesz                ; memsz
    dq 0x1000                ; align
phdrsz equ $ - phdr

_start:
    mov eax, 3               ; SYS_WRITE
    mov edi, 1               ; stdout
    lea rsi, [rel msg]
    mov edx, 17
    int 0x80

    mov eax, 0               ; SYS_EXIT
    mov edi, 42
    int 0x80

msg: db "Hi from ring 3!", 10

filesz equ $ - ehdr
