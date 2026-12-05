#include "syscall.h"

static unsigned long parse_u32(const char *s) {
    unsigned long v = 0;
    if (!s || !*s) return 0;
    while (*s) {
        if (*s < '0' || *s > '9') return 0;
        v = v * 10 + (unsigned long)(*s - '0');
        if (v > 65535) return 0;
        s++;
    }
    return v;
}

static unsigned long parse_ip(const char *s) {
    unsigned long ip = 0, oct = 0;
    unsigned parts = 0;
    if (!s) return 0;
    for (;;) {
        char c = *s++;
        if (c == '.') {
            if (oct > 255 || parts >= 3) return 0;
            ip = (ip << 8) | oct;
            parts++;
            oct = 0;
            continue;
        }
        if (c >= '0' && c <= '9') {
            oct = oct * 10 + (unsigned long)(c - '0');
            if (oct > 255) return 0;
            continue;
        }
        if (c == 0) break;
        return 0;
    }
    if (oct > 255) return 0;
    ip = (ip << 8) | oct;
    return parts == 3 ? ip : 0;
}

static void write_s(const char *s) {
    unsigned long n = 0;
    while (s && s[n]) n++;
    if (n) write(1, s, n);
}

static void write_ip(unsigned long ip) {
    char b[16]; int n = 0;
    unsigned long oct[4] = { (ip >> 24) & 255, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255 };
    for (int i = 0; i < 4; i++) {
        char t[4]; int m = 0;
        unsigned long x = oct[i];
        if (x == 0) t[m++] = '0';
        while (x) { t[m++] = (char)('0' + x % 10); x /= 10; }
        while (m) b[n++] = t[--m];
        if (i != 3) b[n++] = '.';
    }
    write(1, b, (unsigned long)n);
}

static long tcpget_main(long argc, char **argv) {
    unsigned long ip = argc > 1 ? parse_ip(argv[1]) : 0x0A000202;
    unsigned long port = argc > 2 ? parse_u32(argv[2]) : 8000;
    const char *path = argc > 3 ? argv[3] : "/";
    if (!ip || !port || port > 65535) {
        write_s("usage: tcpget <ipv4> [port] [path]\n");
        return 1;
    }

    int s = socket(PINEX_AF_INET, PINEX_SOCK_STREAM, 0);
    if (s < 0) { write_s("tcpget: socket failed\n"); return 1; }
    write_s("tcpget: connecting to "); write_ip(ip); write_s(":");
    char pb[8]; int pn=0; unsigned long pv=port;
    if (pv==0) pb[pn++]='0'; while(pv){pb[pn++]=(char)('0'+pv%10);pv/=10;}
    while(pn) write(1,&pb[--pn],1); write_s("\n");

    if (connect(s, (unsigned int)ip, (unsigned short)port) < 0) {
        write_s("tcpget: connect failed\n"); socket_close(s); return 1;
    }

    char req[384]; int n=0;
    const char *prefix="GET "; const char *mid=" HTTP/1.0\r\nHost: pinex\r\nConnection: close\r\n\r\n";
    while(prefix[n] && n<(int)sizeof(req)-1){ req[n]=prefix[n]; n++; }
    for (int i=0; path[i] && n<(int)sizeof(req)-1; i++) req[n++]=path[i];
    for (int i=0; mid[i] && n<(int)sizeof(req)-1; i++) req[n++]=mid[i];
    if (send(s, req, (unsigned long)n) < 0) { write_s("tcpget: send failed\n"); socket_close(s); return 1; }

    char buf[1024];
    for (;;) {
        long r=recv(s,buf,sizeof(buf));
        if(r<0){ write_s("tcpget: recv failed\n"); socket_close(s); return 1; }
        if(r==0) break;
        write(1,buf,(unsigned long)r);
    }
    socket_close(s);
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call tcpget_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}
