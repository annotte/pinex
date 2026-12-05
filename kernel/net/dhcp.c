// Pinex - minimal DHCP client (RFC 2131, single interface).
// net_dhcp_run() blocks the caller but drains the NIC itself, so it
// works even while interrupts are masked (syscall context) -- same
// pattern as net_dns_resolve() in dns.c.
//
// Discovery flow:
//   DISCOVER (0.0.0.0:68 -> 255.255.255.255:67, broadcast flag set)
//        -> OFFER  (server -> broadcast 255.255.255.255:68)
//   REQUEST (requested IP + server identifier)
//        -> ACK    (server -> broadcast 255.255.255.255:68)
#include <net.h>
#include <string.h>
#include <timer.h>
#include <io.h>
#include "e1000.h"

typedef struct __attribute__((packed)) {
    u8  op;            /* 1 = BOOTREQUEST */
    u8  htype;         /* 1 = Ethernet  */
    u8  hlen;          /* 6 */
    u8  hops;
    u32 xid;           /* network byte order */
    u16 secs;
    u16 flags;         /* 0x8000 = broadcast reply requested */
    u32 ciaddr;        /* client IP (0 if none) */
    u32 yiaddr;        /* "your" IP, filled by server */
    u32 siaddr;        /* server IP */
    u32 giaddr;        /* relay agent IP */
    u8  chaddr[16];    /* client MAC (first 6 bytes used) */
    u8  sname[64];
    u8  file[128];
    u32 magic;         /* DHCP option magic cookie 0x63825363 */
} dhcp_hdr_t;

/* ---- options ---- */
#define DHCP_OP_BOOTREPLY   2
#define DHCP_MAGIC          0x63825363u
#define DHCP_FLAG_BCAST     0x8000u

#define DHCP_TYPE_DISCOVER  1
#define DHCP_TYPE_OFFER     2
#define DHCP_TYPE_REQUEST   3
#define DHCP_TYPE_ACK       5
#define DHCP_TYPE_NAK       6

#define DHCP_OPT_PAD        0
#define DHCP_OPT_END        255
#define DHCP_OPT_SUBNET     1
#define DHCP_OPT_ROUTER     3
#define DHCP_OPT_DNS        6
#define DHCP_OPT_REQ_IP     50
#define DHCP_OPT_MSG_TYPE   53
#define DHCP_OPT_SERVER_ID  54
#define DHCP_OPT_PARAM_REQ  55

#define DHCP_TIMEOUT_MS     6000
#define DHCP_RETRY_MS       1000

#define DHCP_STAGE_IDLE     0
#define DHCP_STAGE_OFFER    1   /* sent DISCOVER, waiting OFFER */
#define DHCP_STAGE_ACK      2   /* sent REQUEST, waiting ACK */

static u64  g_dhcp_tsc_per_ms = 0;

static u32  g_dhcp_xid = 0;
static int  g_dhcp_stage = DHCP_STAGE_IDLE;

static u32  g_offer_ip = 0;     /* yiaddr from OFFER */
static u32  g_offer_server = 0; /* server identifier from OFFER */
static u8   g_offer_booted = 0; /* valid OFFER received */

static int  g_dhcp_done = 0;
static u32  g_ack_ip = 0;
static u32  g_ack_mask = 0;
static u32  g_ack_gw = 0;
static u32  g_ack_dns = 0;

#ifdef DH
static void dh(const char *s) {
    while (*s) {
        int t = 100000;
        while (!(inb(0x3F8 + 5) & 0x20) && --t);
        if (t > 0) outb(0x3F8, *s);
        s++;
    }
}
static inline void dh_hex(u32 v) {
    char buf[11]; buf[0]='0'; buf[1]='x';
    for (int i=9;i>=2;i--){u8 n=v&0xF;buf[i]=n<10?'0'+n:'a'+n-10;v>>=4;}
    buf[10]=0; dh(buf);
}
#else
#define dh(...) ((void)0)
#define dh_hex(v) ((void)0)
#endif

static inline u64 dhcp_rdtsc(void) {
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | lo;
}

/* Calibrate rdtsc against the PIT. Must run with interrupts enabled.
   Called from net_init (same place as net_dns_init). */
void net_dhcp_init(void) {
    u64 t0 = timer_ticks();
    u64 s0 = dhcp_rdtsc();
    while (timer_ticks() - t0 < 50) {
        __asm__ volatile("pause");
    }
    g_dhcp_tsc_per_ms = (dhcp_rdtsc() - s0) / 50;
    if (g_dhcp_tsc_per_ms == 0)
        g_dhcp_tsc_per_ms = 2500000000ULL / 1000;
}

/* ---- DHCP message builder ---- */
static u16 dhcp_build(u8 *pkt, u8 msg_type, u32 req_ip, u32 server_id) {
    dhcp_hdr_t *h = (dhcp_hdr_t *)pkt;
    kmemset(h, 0, sizeof(dhcp_hdr_t));

    h->op    = 1;                 /* BOOTREQUEST */
    h->htype = 1;                 /* Ethernet */
    h->hlen  = 6;
    h->hops  = 0;
    h->xid   = net_htonl(g_dhcp_xid);
    h->secs  = 0;
    h->flags = net_htons(DHCP_FLAG_BCAST);
    h->ciaddr = 0;
    for (int i = 0; i < NET_MAC_LEN; i++)
        h->chaddr[i] = g_net.mac[i];
    h->magic = net_htonl(DHCP_MAGIC);

    u8 *o = pkt + sizeof(dhcp_hdr_t);

    *o++ = DHCP_OPT_MSG_TYPE;
    *o++ = 1;
    *o++ = msg_type;

    if (msg_type == DHCP_TYPE_REQUEST) {
        if (req_ip) {
            *o++ = DHCP_OPT_REQ_IP;
            *o++ = 4;
            *o++ = (u8)(req_ip >> 24);
            *o++ = (u8)(req_ip >> 16);
            *o++ = (u8)(req_ip >> 8);
            *o++ = (u8)(req_ip);
        }
        if (server_id) {
            *o++ = DHCP_OPT_SERVER_ID;
            *o++ = 4;
            *o++ = (u8)(server_id >> 24);
            *o++ = (u8)(server_id >> 16);
            *o++ = (u8)(server_id >> 8);
            *o++ = (u8)(server_id);
        }
    }

    *o++ = DHCP_OPT_PARAM_REQ;     /* request subnet mask, router, dns */
    *o++ = 3;
    *o++ = DHCP_OPT_SUBNET;
    *o++ = DHCP_OPT_ROUTER;
    *o++ = DHCP_OPT_DNS;

    *o++ = DHCP_OPT_END;
    return (u16)(o - pkt);
}

/* ---- response parser ---- */
static u32 dhcp_read32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) |
           ((u32)p[2] << 8)  |  (u32)p[3];
}

void dhcp_handle_response(const u8 *pkt, u16 plen) {
    if (g_dhcp_stage == DHCP_STAGE_IDLE) return;
    if (plen < sizeof(dhcp_hdr_t)) return;

    const dhcp_hdr_t *h = (const dhcp_hdr_t *)pkt;
    if (net_ntohl(h->magic) != DHCP_MAGIC) return;
    if (net_ntohl(h->xid) != g_dhcp_xid) return;
    if (h->op != DHCP_OP_BOOTREPLY) return;

    u8 msg_type = 0;
    u32 mask = 0, router = 0, dns = 0, server_id = 0;

    u16 off = sizeof(dhcp_hdr_t);
    while (off < plen) {
        u8 code = pkt[off++];
        if (code == DHCP_OPT_PAD) continue;
        if (code == DHCP_OPT_END) break;
        if (off >= plen) break;
        u8 len = pkt[off++];
        if (off + len > plen) break;

        switch (code) {
        case DHCP_OPT_MSG_TYPE:  msg_type = pkt[off]; break;
        case DHCP_OPT_SUBNET:    if (len == 4) mask = dhcp_read32(pkt + off); break;
        case DHCP_OPT_ROUTER:    if (len >= 4) router = dhcp_read32(pkt + off); break;
        case DHCP_OPT_DNS:       if (len >= 4) dns = dhcp_read32(pkt + off); break;
        case DHCP_OPT_SERVER_ID: if (len == 4) server_id = dhcp_read32(pkt + off); break;
        default: break;
        }
        off += len;
    }

    dh("[DHCP] reply type="); dh_hex(msg_type);
    dh(" yiaddr="); dh_hex(net_ntohl(h->yiaddr));
    dh(" mask="); dh_hex(mask); dh(" gw="); dh_hex(router); dh(" dns="); dh_hex(dns);
    dh("\r\n");

    if (msg_type == DHCP_TYPE_NAK) {
        g_dhcp_stage = DHCP_STAGE_IDLE;   /* give up */
        return;
    }

    if (msg_type == DHCP_TYPE_OFFER && g_dhcp_stage == DHCP_STAGE_OFFER) {
        g_offer_ip = net_ntohl(h->yiaddr);
        g_offer_server = server_id;
        g_offer_booted = 1;
        return;   /* ACK with the full config comes after REQUEST */
    }

    if (msg_type == DHCP_TYPE_ACK && g_dhcp_stage == DHCP_STAGE_ACK) {
        g_ack_ip   = net_ntohl(h->yiaddr);
        g_ack_mask = mask;
        g_ack_gw   = router;
        g_ack_dns  = dns;
        g_dhcp_done = 1;
    }
}

/* ---- blocking run: DISCOVER -> OFFER -> REQUEST -> ACK ---- */
int net_dhcp_run(void) {
    if (g_dhcp_tsc_per_ms == 0)
        net_dhcp_init();

    u8 pkt[1500];
    u16 len;

    g_dhcp_xid = (u32)(dhcp_rdtsc() ^ 0x0A55CAFEul) | 1;
    g_dhcp_done = 0;
    g_offer_ip = 0;
    g_offer_server = 0;
    g_offer_booted = 0;

    dh("[DHCP] DISCOVER\r\n");
    len = dhcp_build(pkt, DHCP_TYPE_DISCOVER, 0, 0);
    net_udp_send(NET_IP_BCAST, NET_DHCP_CLIENT_PORT,
                 NET_DHCP_SERVER_PORT, pkt, len);

    g_dhcp_stage = DHCP_STAGE_OFFER;
    {
        u64 deadline = dhcp_rdtsc() + (u64)DHCP_TIMEOUT_MS * g_dhcp_tsc_per_ms;
        u64 next_retx = dhcp_rdtsc() + (u64)DHCP_RETRY_MS * g_dhcp_tsc_per_ms;
        while (!g_offer_booted) {
            if (dhcp_rdtsc() >= next_retx) {
                dh("[DHCP] DISCOVER retx\r\n");
                net_udp_send(NET_IP_BCAST, NET_DHCP_CLIENT_PORT,
                             NET_DHCP_SERVER_PORT, pkt, len);
                next_retx = dhcp_rdtsc() + (u64)DHCP_RETRY_MS * g_dhcp_tsc_per_ms;
            }
            e1000_rx_poll();
            if (dhcp_rdtsc() > deadline) break;
            if (g_dhcp_stage != DHCP_STAGE_OFFER) break;   /* NAK */
            __asm__ volatile("pause");
        }
    }

    if (!g_offer_booted) {
        g_dhcp_stage = DHCP_STAGE_IDLE;
        dh("[DHCP] no OFFER\r\n");
        return 0;
    }

    dh("[DHCP] REQUEST ip="); dh_hex(g_offer_ip); dh("\r\n");
    len = dhcp_build(pkt, DHCP_TYPE_REQUEST, g_offer_ip, g_offer_server);
    net_udp_send(NET_IP_BCAST, NET_DHCP_CLIENT_PORT,
                 NET_DHCP_SERVER_PORT, pkt, len);

    g_dhcp_stage = DHCP_STAGE_ACK;
    {
        u64 deadline = dhcp_rdtsc() + (u64)DHCP_TIMEOUT_MS * g_dhcp_tsc_per_ms;
        u64 next_retx = dhcp_rdtsc() + (u64)DHCP_RETRY_MS * g_dhcp_tsc_per_ms;
        while (!g_dhcp_done) {
            if (dhcp_rdtsc() >= next_retx) {
                dh("[DHCP] REQUEST retx\r\n");
                net_udp_send(NET_IP_BCAST, NET_DHCP_CLIENT_PORT,
                             NET_DHCP_SERVER_PORT, pkt, len);
                next_retx = dhcp_rdtsc() + (u64)DHCP_RETRY_MS * g_dhcp_tsc_per_ms;
            }
            e1000_rx_poll();
            if (dhcp_rdtsc() > deadline) break;
            if (g_dhcp_stage != DHCP_STAGE_ACK) break;   /* NAK */
            __asm__ volatile("pause");
        }
    }

    g_dhcp_stage = DHCP_STAGE_IDLE;

    if (!g_dhcp_done) {
        dh("[DHCP] no ACK\r\n");
        return 0;
    }

    g_net.ip      = g_ack_ip;
    g_net.netmask = g_ack_mask ? g_ack_mask : 0xFFFFFF00;
    g_net.gateway = g_ack_gw;
    g_net.dns     = g_ack_dns ? g_ack_dns : (g_ack_gw ? g_ack_gw : 0);

    dh("[DHCP] OK ip="); dh_hex(g_net.ip);
    dh(" mask="); dh_hex(g_net.netmask);
    dh(" gw="); dh_hex(g_net.gateway);
    dh(" dns="); dh_hex(g_net.dns);
    dh("\r\n");
    return 1;
}