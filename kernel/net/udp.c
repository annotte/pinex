
// Pinex - UDP: echo responder on port 1234 + send helper.
#include <net.h>
#include <string.h>
#include <vga.h>
#ifdef DH
#include <io.h>
#endif

typedef struct __attribute__((packed)) {
    u16 src_port;
    u16 dst_port;
    u16 length;
    u16 csum;
} udp_hdr_t;

void udp_handle(const u8 *payload, u16 plen, u32 src_ip, u32 dst_ip) {
    (void)dst_ip;
    if (plen < sizeof(udp_hdr_t)) return;

    const udp_hdr_t *h = (const udp_hdr_t *)payload;
    u16 dst_port = net_ntohs(h->dst_port);
    u16 len = net_ntohs(h->length);
    if (len < sizeof(udp_hdr_t)) return;
    if (len > plen) len = plen;

#ifdef DH
    if (dst_port == NET_DHCP_CLIENT_PORT) {
        const char *s = "[UDP] port68 src="; while (*s) { int t=100000; while(!(inb(0x3F8+5)&0x20)&&--t); if(t>0) outb(0x3F8,*s); s++; }
        { u32 v=src_ip; char b[11]; b[0]='0';b[1]='x'; for(int i=9;i>=2;i--){u8 n=v&0xF;b[i]=n<10?'0'+n:'a'+n-10;v>>=4;} b[10]=0; const char*s=b; while(*s){int t=100000;while(!(inb(0x3F8+5)&0x20)&&--t);if(t>0)outb(0x3F8,*s);s++;} }
        { const char *s="\r\n"; while (*s) { int t=100000; while(!(inb(0x3F8+5)&0x20)&&--t); if(t>0) outb(0x3F8,*s); s++; } }
    }
#endif

    if (dst_port != NET_UDP_ECHO_PORT) {
        if (dst_port == NET_DNS_LOCAL_PORT) {
            if (plen > sizeof(udp_hdr_t))
                dns_handle_response(payload + sizeof(udp_hdr_t),
                                    (u16)(plen - sizeof(udp_hdr_t)));
        } else if (dst_port == NET_DHCP_CLIENT_PORT) {
            if (plen > sizeof(udp_hdr_t))
                dhcp_handle_response(payload + sizeof(udp_hdr_t),
                                     (u16)(plen - sizeof(udp_hdr_t)));
        }
        return;
    }

    net_log("UDP echo from ");
    net_log_ip(src_ip);
    vga_puts(":", ATTR_DEFAULT);
    vga_put_u64(net_ntohs(h->src_port), ATTR_DEFAULT);
    vga_puts(" (", ATTR_DEFAULT);
    vga_put_u64((u64)(len - sizeof(udp_hdr_t)), ATTR_DEFAULT);
    vga_putln(" bytes)", ATTR_DEFAULT);

    /* copy the datagram back verbatim (header + data) */
    net_udp_send(src_ip, net_ntohs(h->dst_port), net_ntohs(h->src_port),
                 payload, len);
}

int net_udp_send(u32 dst_ip, u16 src_port, u16 dst_port,
                 const void *payload, u16 len) {
    u8 pkt[1500];
    u16 total = sizeof(udp_hdr_t) + len;
    if (total > sizeof(pkt)) return -1;

    if (!arp_ip_reachable(dst_ip))
        return -1;

    udp_hdr_t *h = (udp_hdr_t *)pkt;
    h->src_port = net_htons(src_port);
    h->dst_port = net_htons(dst_port);
    h->length = net_htons(total);
    h->csum = 0;   /* UDP checksum off (valid IPv4) */

    kmemcpy(pkt + sizeof(udp_hdr_t), payload, len);

    if (ip_send(dst_ip, NET_IP_PROTO_UDP, pkt, total) != 0)
        return -1;
    return 0;
}
