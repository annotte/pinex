static long syscall(long n, long a1, long a2, long a3) {
    long ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2), "d"(a3) : "memory");
    return ret;
}
void _start(void) {
    const char *m = "test OK\n";
    syscall(3, 1, (long)m, 8);
    syscall(0, 0, 0, 0);
}
