
// Pinex - ARP: cache + request/reply handling.
#include <net.h>
#include <string.h>
#include <timer.h>

typedef struct __attribute__((packed)) {
    u16 htype;
    u16 ptype;
    u8  hlen;
    u8  plen;
    u16 oper;
    u8  sha[NET_MAC_LEN];
    u32 spa;   /* network order */
    u8  tha[NET_MAC_LEN];
    u32 tpa;   /* network order */
} arp_pkt_t;

#define ARP_HTYPE_ETH    1
#define ARP_PTYPE_IP     0x0800
#define ARP_OP_REQUEST   1
#define ARP_OP_REPLY     2

typedef struct {
    u32 ip;             /* host order */
    u8  mac[NET_MAC_LEN];
    bool valid;
} arp_entry_t;

static arp_entry_t g_cache[NET_ARP_CACHE_MAX];
static int g_cache_next = 0;

#define ARP_REQ_INTERVAL_MS  500

static u32  g_pend_ip[NET_ARP_CACHE_MAX];
static u64  g_pend_ms[NET_ARP_CACHE_MAX];
static bool g_pend_valid[NET_ARP_CACHE_MAX];
static int  g_pend_next = 0;

static const u8 bcast_mac[NET_MAC_LEN] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static void arp_insert(u32 ip, const u8 *mac) {
    for (int i = 0; i < NET_ARP_CACHE_MAX; i++) {
        if (g_cache[i].valid && g_cache[i].ip == ip) {
            kmemcpy(g_cache[i].mac, mac, NET_MAC_LEN);
            return;
        }
    }
    arp_entry_t *e = &g_cache[g_cache_next];
    g_cache_next = (g_cache_next + 1) % NET_ARP_CACHE_MAX;
    e->ip = ip;
    kmemcpy(e->mac, mac, NET_MAC_LEN);
    e->valid = true;
}

const u8 *arp_lookup(u32 ip) {
    for (int i = 0; i < NET_ARP_CACHE_MAX; i++) {
        if (g_cache[i].valid && g_cache[i].ip == ip)
            return g_cache[i].mac;
    }
    return NULL;
}

void arp_send_request(u32 target_ip) {
    u64 now = timer_uptime_ms();

    /* rate-limit requests per target (avoid retry storms when RX is stalled) */
    int found = g_pend_next;
    for (int i = 0; i < NET_ARP_CACHE_MAX; i++) {
        if (!g_pend_valid[i]) {
            found = i;
            break;
        }
        if (g_pend_ip[i] == target_ip) {
            found = i;
            break;
        }
    }
    g_pend_next = (g_pend_next + 1) % NET_ARP_CACHE_MAX;
    if (g_pend_valid[found] && g_pend_ip[found] == target_ip &&
        now - g_pend_ms[found] < ARP_REQ_INTERVAL_MS)
        return;
    g_pend_valid[found] = true;
    g_pend_ip[found] = target_ip;
    g_pend_ms[found] = now;

    arp_pkt_t req;

    req.htype = net_htons(ARP_HTYPE_ETH);
    req.ptype = net_htons(ARP_PTYPE_IP);
    req.hlen = NET_MAC_LEN;
    req.plen = 4;
    req.oper = net_htons(ARP_OP_REQUEST);
    kmemcpy(req.sha, g_net.mac, NET_MAC_LEN);
    req.spa = net_htonl(g_net.ip);
    kmemset(req.tha, 0, NET_MAC_LEN);
    req.tpa = net_htonl(target_ip);

    net_tx_eth(NET_ETHTYPE_ARP, bcast_mac, &req, sizeof(req));
}

void arp_handle(const u8 *payload, u16 len) {
    if (len < sizeof(arp_pkt_t)) return;

    arp_pkt_t *a = (arp_pkt_t *)payload;

    if (net_ntohs(a->htype) != ARP_HTYPE_ETH) return;
    if (net_ntohs(a->ptype) != ARP_PTYPE_IP) return;
    if (a->hlen != NET_MAC_LEN || a->plen != 4) return;

    u32 spa = net_ntohl(a->spa);
    u32 tpa = net_ntohl(a->tpa);

    /* learn the sender (for both requests and replies) */
    if (spa != 0)
        arp_insert(spa, a->sha);

    u16 oper = net_ntohs(a->oper);

    if (oper == ARP_OP_REQUEST && tpa == g_net.ip) {
        arp_pkt_t rep;

        rep.htype = net_htons(ARP_HTYPE_ETH);
        rep.ptype = net_htons(ARP_PTYPE_IP);
        rep.hlen = NET_MAC_LEN;
        rep.plen = 4;
        rep.oper = net_htons(ARP_OP_REPLY);
        kmemcpy(rep.sha, g_net.mac, NET_MAC_LEN);
        rep.spa = net_htonl(g_net.ip);
        kmemcpy(rep.tha, a->sha, NET_MAC_LEN);
        rep.tpa = a->spa;

        net_tx_eth(NET_ETHTYPE_ARP, a->sha, &rep, sizeof(rep));
    }
}
