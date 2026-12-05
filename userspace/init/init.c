static long syscall(long n, long a1, long a2, long a3) {
    long ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2), "d"(a3) : "memory");
    return ret;
}

static void print(const char *s) {
    unsigned long len = 0;
    while (s[len]) len++;
    syscall(3, 1, (long)s, len);
}

void _start(void) {
    print("init: started\n");
    for (;;) {
        print("init: fork\n");
        long pid = syscall(1, 0, 0, 0);
        if (pid < 0) { print("init: fork failed\n"); break; }
        print("init: forked pid=");
        {
            char buf[16];
            int i = 0;
            long n = pid;
            if (n == 0) { buf[i++] = '0'; }
            else {
                char tmp[16];
                int j = 0;
                while (n) { tmp[j++] = '0' + (n % 10); n /= 10; }
                while (j) buf[i++] = tmp[--j];
            }
            buf[i] = '\n';
            syscall(3, 1, (long)buf, i);
        }
        if (pid == 0) {
            print("init: exec /bin/acsh\n");
            syscall(9, (long)"/bin/acsh", 0, 0);
            print("init: exec failed\n");
            syscall(0, 1, 0, 0);
        }
        print("init: waiting\n");
        for (;;) {
            long r = syscall(27, pid, 0, 0);
            if (r != 0) break;
            for (volatile int j = 0; j < 100000; j++);
        }
        print("init: wait done\n");
    }
}
