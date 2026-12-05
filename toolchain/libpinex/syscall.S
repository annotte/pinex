.text

.global syscall
.type syscall, @function
syscall:
    /* syscall(num,a1,a2,a3) -> int 0x80 ABI */
    movq %rdi, %rax
    movq %rsi, %rdi
    movq %rdx, %rsi
    movq %rcx, %rdx
    int $0x80
    ret
.size syscall, .-syscall

.global syscall6
.type syscall6, @function
syscall6:
    /* C ABI: rdi=num,rsi=a1,rdx=a2,rcx=a3,r8=a4,r9=a5,8(%rsp)=a6 */
    movq %rdi, %rax
    movq %rsi, %rdi
    movq %rdx, %rsi
    movq %rcx, %rdx
    movq %r8,  %r10
    movq %r9,  %r8
    movq 8(%rsp), %r9
    int $0x80
    ret
.size syscall6, .-syscall6
