
.section .text
.global _start
.type _start, @function

_start:
    xorq %rbp, %rbp

    popq %rdi          # argc
    movq %rsp, %rsi    # argv

    andq $~15, %rsp

    call main

    movq %rax, %rdi    # exit code
    movq $0, %rax      # SYS_EXIT
    int $0x80

    hlt
.size _start, .-_start
