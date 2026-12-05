
// Pinex - network glue: config, Ethernet framing, RX dispatch, checksum.
#include <net.h>
#include <vga.h>
#include <string.h>
#include "e1000.h"
#include "tcp.h"

/* Default static config — override via -DNET_IP_DEFAULT=0x... etc.
   (Makefile sets these for `make run-net` to match QEMU slirp). */
#ifndef NET_IP_DEFAULT
#define NET_IP_DEFAULT      0xC0A80164u   /* 192.168.1.100 */
#endif
#ifndef NET_MASK_DEFAULT
#define NET_MASK_DEFAULT    0xFFFFFF00u   /* 255.255.255.0  */
#endif
#ifndef NET_GW_DEFAULT
#define NET_GW_DEFAULT      0xC0A80101u   /* 192.168.1.1    */
#endif
#ifndef NET_DNS_DEFAULT
#define NET_DNS_DEFAULT     0             /* 0 → fall back to the gateway */
#endif

net_config_t g_net;

static int  g_ready = 0;
static char g_log_buf[40];

static void ip_to_str(u32 ip, char *out) {
    char oct[8];
    int p = 0;
    ku64_to_dec((ip >> 24) & 0xFF, oct); for (int i = 0; oct[i]; i++) out[p++] = oct[i];
    out[p++] = '.';
    ku64_to_dec((ip >> 16) & 0xFF, oct); for (int i = 0; oct[i]; i++) out[p++] = oct[i];
    out[p++] = '.';
    ku64_to_dec((ip >> 8) & 0xFF, oct);  for (int i = 0; oct[i]; i++) out[p++] = oct[i];
    out[p++] = '.';
    ku64_to_dec(ip & 0xFF, oct);         for (int i = 0; oct[i]; i++) out[p++] = oct[i];
    out[p] = '\0';
}

void net_log(const char *s) {
    vga_puts("  [NET] ", ATTR_DEFAULT);
    vga_putln(s, ATTR_DEFAULT);
}

void net_log_ip(u32 ip) {
    ip_to_str(ip, g_log_buf);
    vga_puts(g_log_buf, ATTR_DEFAULT);
}

void net_log_mac(const u8 *mac) {
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 0; i < 6; i++) {
        g_log_buf[i * 2] = hex[mac[i] >> 4];
        g_log_buf[i * 2 + 1] = hex[mac[i] & 0xF];
        g_log_buf[i * 2 + 2] = 0;
    }
    vga_puts(g_log_buf, ATTR_DEFAULT);
}

/* ---- one's-complement internet checksum ---- */
u32 net_checksum(const void *data, u16 len) {
    const u8 *p = (const u8 *)data;
    u32 sum = 0;
    u16 n = len / 2;
    for (u16 i = 0; i < n; i++)
        sum += ((u32)((u16)p[i * 2] << 8)) | p[i * 2 + 1];
    if (len & 1)
        sum += (u32)p[len - 1] << 8;
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return (u16)~sum;
}

/* Store INTO wire structs: the checksum field must be in network byte order,
   but the packed structs are little-endian. Return the byte-swapped value so
   assignment writes the correct on-wire byte order. */
u32 net_checksum_wire(const void *data, u16 len) {
    return net_htons((u16)net_checksum(data, len));
}

/* ---- TX: build an Ethernet frame and hand it to the NIC ---- */
void net_tx_eth(u16 ethertype, const u8 *dst_mac,
                const void *payload, u16 payload_len) {
    u8 frame[1518];
    u16 total = payload_len + NET_ETH_HLEN;
    if (total > sizeof(frame)) return;

    kmemcpy(frame, dst_mac, NET_MAC_LEN);
    kmemcpy(frame + NET_MAC_LEN, g_net.mac, NET_MAC_LEN);
    frame[12] = (u8)(ethertype >> 8);
    frame[13] = (u8)(ethertype & 0xFF);
    kmemcpy(frame + NET_ETH_HLEN, payload, payload_len);

    e1000_transmit(frame, total);
}

/* ---- RX: Ethernet dispatch ---- */
void net_rx_eth(const u8 *frame, u16 len) {
    if (len < NET_ETH_HLEN) return;

    u16 ethertype = (u16)((frame[12] << 8) | frame[13]);
    const u8 *payload = frame + NET_ETH_HLEN;
    u16 plen = (u16)(len - NET_ETH_HLEN);

    switch (ethertype) {
    case NET_ETHTYPE_ARP: arp_handle(payload, plen); break;
    case NET_ETHTYPE_IP:  ip_handle(payload, plen);  break;
    default: break;
    }
}

/* ---- poll the NIC (called from the timer tick) ---- */
void net_poll(void) {
    if (g_ready)
        e1000_rx_poll();
    tcp_poll();
}

int net_link_up(void) {
    return e1000_link_up();
}

const u8 *net_mac(void) {
    return g_net.mac;
}

u32 net_ip(void) {
    return g_net.ip;
}

void net_get_info(net_info_t *out) {
    if (!out) return;
    out->link_up  = e1000_link_up();
    kmemcpy(out->mac, g_net.mac, NET_MAC_LEN);
    out->ip       = g_net.ip;
    out->netmask  = g_net.netmask;
    out->gateway  = g_net.gateway;
    out->dns      = g_net.dns;
    e1000_get_stats(&out->rx_packets, &out->tx_packets,
                    &out->rx_bytes, &out->tx_bytes);
}

void net_init(void) {
    if (e1000_init() != 0) {
        net_log("no Intel e1000/e1000e NIC found");
        return;
    }

    kmemcpy(g_net.mac, e1000_mac(), NET_MAC_LEN);

    g_ready = 1;
    e1000_set_rx_cb(net_rx_eth);
    net_dns_init();
    net_dhcp_init();

    /* Try DHCP first (Dexp Aquilon / T490s on a real LAN). On success the
       lease is applied to g_net; fall back to the static -DNET_* config. */
    g_net.ip      = 0;
    g_net.netmask = 0xFFFFFF00;
    g_net.gateway = 0;
    g_net.dns     = 0;

    if (net_dhcp_run() != 0) {
        vga_puts("  [NET] DHCP lease acquired. IP=", ATTR_DEFAULT);
        net_log_ip(g_net.ip);
        vga_puts("  gw=", ATTR_DEFAULT);
        net_log_ip(g_net.gateway);
        vga_puts("  dns=", ATTR_DEFAULT);
        net_log_ip(g_net.dns);
        vga_putln("", ATTR_DEFAULT);
    } else {
        g_net.ip      = NET_IP_DEFAULT;
        g_net.netmask = NET_MASK_DEFAULT;
        g_net.gateway = NET_GW_DEFAULT;
        g_net.dns     = NET_DNS_DEFAULT ? NET_DNS_DEFAULT : g_net.gateway;

        /* QEMU gives guests MACs starting 52:54:00 and runs slirp (10.0.2.0/24,
           DNS 10.0.2.3). Auto-adapt unless the build explicitly set a config
           via -DNET_* (e.g. `make run-net`). */
        if (NET_DNS_DEFAULT == 0 &&
            g_net.mac[0] == 0x52 && g_net.mac[1] == 0x54 && g_net.mac[2] == 0x00) {
            g_net.ip      = 0x0A00020F;   /* 10.0.2.15 */
            g_net.netmask = 0xFFFFFF00;   /* 255.255.255.0 */
            g_net.gateway = 0x0A000202;   /* 10.0.2.2 */
            g_net.dns     = 0x0A000203;   /* 10.0.2.3 */
        }
    }

    vga_puts("  [NET] link=", ATTR_DEFAULT);
    vga_puts(net_link_up() ? "UP" : "DOWN", ATTR_DEFAULT);
    vga_puts("  MAC=", ATTR_DEFAULT);
    net_log_mac(g_net.mac);
    vga_puts("  IP=", ATTR_DEFAULT);
    net_log_ip(g_net.ip);
    vga_puts("  mask=", ATTR_DEFAULT);
    net_log_ip(g_net.netmask);
    vga_puts("  gw=", ATTR_DEFAULT);
    net_log_ip(g_net.gateway);
    vga_puts("  dns=", ATTR_DEFAULT);
    net_log_ip(g_net.dns);
    vga_putln("", ATTR_DEFAULT);
}
