#ifndef NET_H
#define NET_H

#include <types.h>

static inline u16 net_htons(u16 v) {
    return (u16)(((v & 0xFF) << 8) | ((v >> 8) & 0xFF));
}
static inline u16 net_ntohs(u16 v) { return net_htons(v); }
static inline u32 net_htonl(u32 v) {
    return ((v & 0xFFu) << 24) | ((v & 0xFF00u) << 8) |
           ((v >> 8) & 0xFF00u) | ((v >> 24) & 0xFFu);
}
static inline u32 net_ntohl(u32 v) { return net_htonl(v); }

#define NET_MAC_LEN        6
#define NET_ETH_HLEN       14
#define NET_UDP_ECHO_PORT  1234
#define NET_DNS_LOCAL_PORT 53000
#define NET_DNS_SERVER_PORT 53

#define NET_DHCP_CLIENT_PORT 68
#define NET_DHCP_SERVER_PORT 67

#define NET_ETHTYPE_IP     0x0800
#define NET_ETHTYPE_ARP    0x0806

#define NET_IP_PROTO_ICMP  1
#define NET_IP_PROTO_UDP   17
#define NET_IP_PROTO_TCP   6

#define NET_IP_BCAST       0xFFFFFFFFu

#define NET_ARP_CACHE_MAX  8
#define NET_ICMP_REPLY_MAX 8

/* ---- host-order network config ---- */
typedef struct {
    u8  mac[NET_MAC_LEN];
    u32 ip;        /* host order */
    u32 netmask;   /* host order */
    u32 gateway;   /* host order */
    u32 dns;       /* host order */
} net_config_t;

/* Layout shared with userspace (see toolchain/libpinex/syscall.h). */
typedef struct {
    int  link_up;
    u8   mac[NET_MAC_LEN];
    u32  ip;
    u32  netmask;
    u32  gateway;
    u32  dns;
    u64  rx_packets;
    u64  tx_packets;
    u64  rx_bytes;
    u64  tx_bytes;
} net_info_t;

typedef struct {
    u32  src_ip;   /* host order */
    u16  id;
    u16  seq;
} net_icmp_reply_t;

/* ---- life cycle ---- */
void net_init(void);
void net_poll(void);

/* ---- config access ---- */
int         net_link_up(void);
const u8   *net_mac(void);
u32         net_ip(void);
void        net_get_info(net_info_t *out);

/* ---- TX ---- */
int net_udp_send(u32 dst_ip, u16 src_port, u16 dst_port,
                 const void *payload, u16 len);
int net_icmp_echo(u32 dst_ip, u16 id, u16 seq);
int net_icmp_pop_reply(net_icmp_reply_t *out);

/* ---- internal (shared between net/ files) ---- */
u32  net_checksum(const void *data, u16 len);
u32  net_checksum_wire(const void *data, u16 len);
void net_tx_eth(u16 ethertype, const u8 *dst_mac,
                const void *payload, u16 payload_len);
void net_rx_eth(const u8 *frame, u16 len);

void net_log(const char *s);
void net_log_mac(const u8 *mac);
void net_log_ip(u32 ip_host);

extern net_config_t g_net;

/* ---- cross-file declarations (net/arp.c, net/ip.c) ---- */
void        arp_handle(const u8 *payload, u16 len);
void        arp_send_request(u32 target_ip);
const u8   *arp_lookup(u32 ip);
void        ip_handle(const u8 *frame, u16 len);
int         ip_send(u32 dst_ip, u8 proto, const void *payload, u16 payload_len);
int         arp_ip_reachable(u32 ip);
void        udp_handle(const u8 *payload, u16 plen, u32 src, u32 dst);
void        tcp_handle_ipv4(const u8 *payload, u16 plen, u32 src, u32 dst);
void        dns_handle_response(const u8 *payload, u16 plen);
u32         net_dns_resolve(const char *name);
void        net_dns_init(void);
void        dhcp_handle_response(const u8 *payload, u16 plen);
int         net_dhcp_run(void);
void        net_dhcp_init(void);

#endif
