#include "syscall.h"

static unsigned long parse_ip(const char *s) {
    unsigned long ip = 0, oct = 0;
    unsigned parts = 0;
    for (; *s; s++) {
        if (*s == '.') {
            if (oct > 255) return 0;
            ip = (ip << 8) | oct;
            parts++;
            oct = 0;
        } else if (*s >= '0' && *s <= '9') {
            oct = oct * 10 + (*s - '0');
            if (oct > 255) return 0;
        } else {
            return 0;
        }
    }
    if (oct > 255) return 0;
    ip = (ip << 8) | oct;
    parts++;
    return (parts == 4) ? ip : 0;
}

static void print_ip(unsigned long ip) {
    printf("%lu.%lu.%lu.%lu",
           (ip >> 24) & 0xFF, (ip >> 16) & 0xFF,
           (ip >> 8) & 0xFF, ip & 0xFF);
}

static void print_stats(net_info_t *info) {
    printf("  link=%s ip=", info->link_up ? "up" : "down");
    print_ip(info->ip);
    printf(" gw=");
    print_ip(info->gateway);
    printf(" dns=");
    print_ip(info->dns);
    printf(" rx_pkts=%lu tx_pkts=%lu\n", info->rx_packets, info->tx_packets);
}

static long ping_main(long argc, char **argv) {
    unsigned long dst = 0;
    int parsed = 0;
    if (argc > 1 && argv[1] && argv[1][0]) {
        dst = parse_ip(argv[1]);
        if (dst) parsed = 1;
    }

    net_info_t info;
    if (net_getinfo(&info) != 0) {
        write(1, "ping: network unavailable\n", 26);
        return 1;
    }
    if (!info.link_up) {
        write(1, "ping: link is down\n", 19);
        return 1;
    }

    if (!parsed) {
        if (argc > 1) {
            dst = net_dns_resolve(argv[1]);
            if (!dst) {
                write(1, "ping: cannot resolve '", 22);
                unsigned long n = 0;
                while (argv[1][n]) n++;
                write(1, argv[1], n);
                write(1, "'\n", 2);
                return 1;
            }
        } else {
            dst = info.gateway;
        }
    }

    write(1, "PING ", 5);
    print_ip(dst);
    write(1, "\n", 1);

    unsigned int seq;
    for (seq = 0; seq < 4; seq++) {
        int sent = net_ping(dst, 0x1234, seq);
        if (sent != 0)
            write(1, "  (ARP resolution in progress)\n", 32);

        int got = 0;
        for (int t = 0; t < 15; t++) {
            if (sent != 0 && (t % 2) == 0)
                sent = net_ping(dst, 0x1234, seq);

            net_icmp_reply_t r;
            int rr = net_icmp_reply(&r);
            if (rr > 0) {
                if (r.src_ip == dst) {
                    printf("reply from ");
                    print_ip(r.src_ip);
                    printf(" id=%u seq=%u\n", r.id, r.seq);
                    got = 1;
                    break;
                }
            } else if (rr < 0) {
                break;
            }
            sleep(100);
        }
        if (!got) {
            printf("timeout for seq %u\n", seq);
        }
        sleep(200);
    }

    net_getinfo(&info);
    print_stats(&info);
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call ping_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}
