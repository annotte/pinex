
// Pinex - IPv4 (RX/TX, checksum) + ICMP (echo request/reply).
#include <net.h>
#include <string.h>
#include <vga.h>

typedef struct __attribute__((packed)) {
    u8  ver_ihl;
    u8  tos;
    u16 total_len;
    u16 id;
    u16 frag;
    u8  ttl;
    u8  proto;
    u16 hdr_csum;
    u32 src;
    u32 dst;
} ip_hdr_t;

typedef struct __attribute__((packed)) {
    u8  type;
    u8  code;
    u16 csum;
    u16 id;
    u16 seq;
} icmp_hdr_t;

#define ICMP_TYPE_ECHO_REPLY   0
#define ICMP_TYPE_ECHO_REQUEST 8

#define IP_DEF_TTL 64

static const u8 bcast_mac[NET_MAC_LEN] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static u16 g_ip_id = 0;

static net_icmp_reply_t g_replies[NET_ICMP_REPLY_MAX];
static int g_reply_head = 0;
static int g_reply_count = 0;

static void icmp_echo_reply_record(u32 src_ip, u16 id, u16 seq) {
    if (g_reply_count < NET_ICMP_REPLY_MAX) {
        g_replies[g_reply_head].src_ip = src_ip;
        g_replies[g_reply_head].id = id;
        g_replies[g_reply_head].seq = seq;
        g_reply_head = (g_reply_head + 1) % NET_ICMP_REPLY_MAX;
        g_reply_count++;
    }
}

int net_icmp_pop_reply(net_icmp_reply_t *out) {
    if (g_reply_count == 0) return 0;
    int idx = (g_reply_head - g_reply_count + NET_ICMP_REPLY_MAX) % NET_ICMP_REPLY_MAX;
    *out = g_replies[idx];
    g_reply_count--;
    return 1;
}

/* ---- ICMP ---- */
static void icmp_handle(const u8 *payload, u16 len, u32 src_ip) {
    if (len < sizeof(icmp_hdr_t)) return;

    const icmp_hdr_t *h = (const icmp_hdr_t *)payload;

    if (h->type == ICMP_TYPE_ECHO_REQUEST) {
        u8 reply[1500];
        if (len > sizeof(reply)) return;

        kmemcpy(reply, payload, len);
        icmp_hdr_t *r = (icmp_hdr_t *)reply;
        r->type = ICMP_TYPE_ECHO_REPLY;
        r->code = 0;
        r->csum = 0;
        r->csum = (u16)net_checksum_wire(reply, len);

        net_log("ICMP echo request -> reply: ");
        net_log_ip(src_ip);
        vga_putln("", ATTR_DEFAULT);

        ip_send(src_ip, NET_IP_PROTO_ICMP, reply, len);
    } else if (h->type == ICMP_TYPE_ECHO_REPLY) {
        net_log("ICMP echo reply from ");
        net_log_ip(src_ip);
        vga_puts(" (id=", ATTR_DEFAULT);
        vga_put_u64(net_ntohs(h->id), ATTR_DEFAULT);
        vga_puts(" seq=", ATTR_DEFAULT);
        vga_put_u64(net_ntohs(h->seq), ATTR_DEFAULT);
        vga_putln(")", ATTR_DEFAULT);
        icmp_echo_reply_record(src_ip, net_ntohs(h->id), net_ntohs(h->seq));
    }
}

int net_icmp_echo(u32 dst_ip, u16 id, u16 seq) {
    u8 pkt[1500];
    const u16 data_len = 56;

    if (!arp_ip_reachable(dst_ip))
        return -1;

    icmp_hdr_t *h = (icmp_hdr_t *)pkt;
    h->type = ICMP_TYPE_ECHO_REQUEST;
    h->code = 0;
    h->csum = 0;
    h->id = net_htons(id);
    h->seq = net_htons(seq);
    u8 *data = pkt + sizeof(icmp_hdr_t);
    for (u16 i = 0; i < data_len; i++)
        data[i] = (u8)('A' + (i % 26));
    u16 plen = sizeof(icmp_hdr_t) + data_len;
    h->csum = (u16)net_checksum_wire(pkt, plen);

    return ip_send(dst_ip, NET_IP_PROTO_ICMP, pkt, plen);
}

/* ---- IPv4 RX ---- */
void ip_handle(const u8 *frame, u16 len) {
    if (len < sizeof(ip_hdr_t)) return;

    const ip_hdr_t *h = (const ip_hdr_t *)frame;

    if ((h->ver_ihl >> 4) != 4) return;
    u16 ihl = (u16)((h->ver_ihl & 0x0F) * 4);
    if (ihl < sizeof(ip_hdr_t)) return;

    u16 total = net_ntohs(h->total_len);
    if (total < ihl) return;
    if (total > len) total = len;

    u32 src = net_ntohl(h->src);
    u32 dst = net_ntohl(h->dst);

    if (dst != g_net.ip && dst != NET_IP_BCAST) return;
    if ((dst & g_net.netmask) != (g_net.ip & g_net.netmask) && dst != NET_IP_BCAST) return;

    const u8 *payload = frame + ihl;
    u16 plen = (u16)(total - ihl);

    switch (h->proto) {
    case NET_IP_PROTO_ICMP: icmp_handle(payload, plen, src); break;
    case NET_IP_PROTO_UDP:  udp_handle(payload, plen, src, dst); break;
    case NET_IP_PROTO_TCP:  tcp_handle_ipv4(payload, plen, src, dst); break;
    default: break;
    }
}

/* ---- IPv4 TX ---- */
int ip_send(u32 dst_ip, u8 proto, const void *payload, u16 payload_len) {
    u8 pkt[1500];
    u16 total = sizeof(ip_hdr_t) + payload_len;
    if (total > sizeof(pkt)) return -1;

    u8 dst_mac[NET_MAC_LEN];
    if (dst_ip == NET_IP_BCAST) {
        kmemcpy(dst_mac, bcast_mac, NET_MAC_LEN);
    } else {
        u32 target = ((dst_ip & g_net.netmask) == (g_net.ip & g_net.netmask))
                         ? dst_ip : g_net.gateway;
        const u8 *m = arp_lookup(target);
        if (!m) {
            arp_send_request(target);
            return -1;   /* drop for now; retry after ARP reply */
        }
        kmemcpy(dst_mac, m, NET_MAC_LEN);
    }

    ip_hdr_t *h = (ip_hdr_t *)pkt;
    h->ver_ihl = 0x45;
    h->tos = 0;
    h->total_len = net_htons(total);
    h->id = net_htons(++g_ip_id);
    h->frag = 0;
    h->ttl = IP_DEF_TTL;
    h->proto = proto;
    h->hdr_csum = 0;
    h->src = net_htonl(g_net.ip);
    h->dst = net_htonl(dst_ip);
    h->hdr_csum = (u16)net_checksum_wire(pkt, sizeof(ip_hdr_t));

    kmemcpy(pkt + sizeof(ip_hdr_t), payload, payload_len);

    net_tx_eth(NET_ETHTYPE_IP, dst_mac, pkt, total);
    return 0;
}

int arp_ip_reachable(u32 ip) {
    if (ip == NET_IP_BCAST) return 1;
    u32 target = ((ip & g_net.netmask) == (g_net.ip & g_net.netmask))
                     ? ip : g_net.gateway;
    if (arp_lookup(target))
        return 1;
    arp_send_request(target);
    return 0;
}
