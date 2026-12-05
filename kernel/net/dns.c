
// Pinex - minimal DNS client (A record over UDP, no caching).
// net_dns_resolve() blocks the caller but drains the NIC itself, so it
// works even while interrupts are masked (syscall context).
#include <net.h>
#include <string.h>
#include <timer.h>
#include "e1000.h"

typedef struct __attribute__((packed)) {
    u16 id;
    u16 flags;
    u16 qdcount;
    u16 ancount;
    u16 nscount;
    u16 arcount;
} dns_hdr_t;

#define DNS_FLAG_QR    0x8000
#define DNS_FLAG_RD    0x0100
#define DNS_RCODE_MASK 0x000F

#define DNS_TYPE_A   1
#define DNS_CLASS_IN 1

#define DNS_TIMEOUT_MS   5000
#define DNS_RETRY_MS     500

static u64 g_tsc_per_ms = 0;

static u16 g_dns_id = 0;
static int g_dns_pending = 0;
static u32 g_dns_result = 0;

static inline u64 dns_rdtsc(void) {
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | lo;
}

/* Calibrate rdtsc against the PIT. Must run with interrupts enabled
   (the PIT keeps ticking) — call from net_init, not from a syscall. */
void net_dns_init(void) {
    u64 t0 = timer_ticks();
    u64 s0 = dns_rdtsc();
    while (timer_ticks() - t0 < 50) {
        __asm__ volatile("pause");
    }
    u64 cycles = dns_rdtsc() - s0;
    g_tsc_per_ms = cycles / 50;
    if (g_tsc_per_ms == 0)
        g_tsc_per_ms = 2500000000ULL / 1000;   /* fallback: assume 2.5 GHz */
}

/* ---- packet builders / parsers ---- */
static u16 dns_build_name(u8 *out, const char *name) {
    u16 n = 0;
    const char *p = name;
    while (*p) {
        const char *dot = p;
        while (*dot && *dot != '.') dot++;
        u16 l = (u16)(dot - p);
        if (l > 63) l = 63;
        out[n++] = (u8)l;
        for (u16 i = 0; i < l; i++) out[n++] = (u8)p[i];
        if (!*dot) break;
        p = dot + 1;
    }
    out[n++] = 0;
    return n;
}

static u16 dns_build_query(u8 *pkt, const char *name) {
    dns_hdr_t *h = (dns_hdr_t *)pkt;
    g_dns_id = (u16)((dns_rdtsc() ^ 0x9E37) & 0xFFFF);
    h->id = net_htons(g_dns_id);
    h->flags = net_htons(DNS_FLAG_RD);
    h->qdcount = net_htons(1);
    h->ancount = 0;
    h->nscount = 0;
    h->arcount = 0;

    u16 off = sizeof(dns_hdr_t);
    off += dns_build_name(pkt + off, name);
    pkt[off++] = 0;
    pkt[off++] = DNS_TYPE_A;
    pkt[off++] = 0;
    pkt[off++] = DNS_CLASS_IN;
    return off;
}

/* Parse a (possibly pointer-compressed) DNS name.
   Returns the resolved read position; *field_end gets the offset just
   after the name field in the record. */
static u16 dns_skip_name(const u8 *pkt, u16 len, u16 off, u16 *field_end) {
    u16 cur = off;
    u16 jumps = 0;
    while (cur < len) {
        u8 b = pkt[cur];
        if (b == 0) {
            cur++;
            break;
        }
        if ((b & 0xC0) == 0xC0) {
            if (cur + 1 >= len) { cur = len; break; }
            if (jumps++ == 0)
                *field_end = (u16)(cur + 2);
            if (jumps > 4) { cur = len; break; }
            cur = (u16)(((u16)(b & 0x3F) << 8) | pkt[cur + 1]);
        } else {
            cur = (u16)(cur + 1 + b);
            if (jumps == 0)
                *field_end = cur;
        }
    }
    if (jumps == 0)
        *field_end = cur;
    return cur;
}

void dns_handle_response(const u8 *pkt, u16 plen) {
    if (!g_dns_pending || plen < sizeof(dns_hdr_t)) return;

    const dns_hdr_t *h = (const dns_hdr_t *)pkt;
    if (net_ntohs(h->id) != g_dns_id) return;
    u16 flags = net_ntohs(h->flags);
    if (!(flags & DNS_FLAG_QR)) return;
    if ((flags & DNS_RCODE_MASK) != 0) {   /* NXDOMAIN etc. */
        g_dns_pending = 0;
        g_dns_result = 0;
        return;
    }

    u16 qd = net_ntohs(h->qdcount);
    u16 an = net_ntohs(h->ancount);
    u16 off = sizeof(dns_hdr_t);

    for (u16 i = 0; i < qd; i++) {
        u16 ne;
        if (dns_skip_name(pkt, plen, off, &ne) >= plen) return;
        off = (u16)(ne + 4);               /* qtype + qclass */
        if (off > plen) return;
    }

    g_dns_result = 0;
    for (u16 i = 0; i < an; i++) {
        u16 ne;
        if (dns_skip_name(pkt, plen, off, &ne) >= plen) return;
        if (ne + 10 > plen) return;        /* type + class + ttl + rdlength */
        u16 type = (u16)((pkt[ne] << 8) | pkt[ne + 1]);
        u16 rdlen = (u16)((pkt[ne + 8] << 8) | pkt[ne + 9]);
        u16 d = (u16)(ne + 10);
        if (d + rdlen > plen) return;
        if (type == DNS_TYPE_A && rdlen == 4) {
            g_dns_result = ((u32)pkt[d] << 24) | ((u32)pkt[d + 1] << 16) |
                           ((u32)pkt[d + 2] << 8) | (u32)pkt[d + 3];
            break;
        }
        off = (u16)(d + rdlen);
    }

    g_dns_pending = 0;
}

/* Blocking resolve. Drains the NIC directly so it works even though the
   timer interrupt is masked while the caller is inside a syscall. */
u32 net_dns_resolve(const char *name) {
    u8 qbuf[512];
    u16 qlen;

    if (!name || !*name || g_tsc_per_ms == 0)
        return 0;

    qlen = dns_build_query(qbuf, name);
    g_dns_pending = 1;
    g_dns_result = 0;

    u64 deadline = dns_rdtsc() + (u64)DNS_TIMEOUT_MS * g_tsc_per_ms;
    u64 next_send = dns_rdtsc();
    int sent = 0;

    while (g_dns_pending) {
        if (!sent && dns_rdtsc() >= next_send) {
            if (net_udp_send(g_net.dns, NET_DNS_LOCAL_PORT,
                             NET_DNS_SERVER_PORT, qbuf, qlen) == 0) {
                sent = 1;
            } else {
                next_send = dns_rdtsc() + (u64)DNS_RETRY_MS * g_tsc_per_ms;
            }
        }
        e1000_rx_poll();
        if (dns_rdtsc() > deadline)
            break;
        __asm__ volatile("pause");
    }

    g_dns_pending = 0;
    return g_dns_result;
}
