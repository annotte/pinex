/* Pinex - small IPv4 TCP stack.
 *
 * Design goal for Stage 6: a compact, poll-driven TCP/IPv4 implementation
 * suitable for userspace tools (telnet/curl/pmp) before growing into a full
 * socket subsystem.  It supports:
 *   - active open (SYN/SYN-ACK/ACK)
 *   - passive listen/accept
 *   - reliable in-order data with one outstanding segment per socket
 *   - FIN/ACK close
 *   - retransmission timer
 *
 * It deliberately omits congestion control, SACK, timestamps, window scaling,
 * fragmentation, urgent data and simultaneous open.  The advertised receive
 * window is our fixed kernel buffer size.
 */
#include <net.h>
#include <process.h>
#include <timer.h>
#include <string.h>
#include <mm.h>
#include "tcp.h"

#define TCP_MAX_SOCKETS 8
#define TCP_RX_SIZE     8192
#define TCP_TX_SIZE     1024
#define TCP_MSS         1024
#define TCP_WINDOW      TCP_RX_SIZE
#define TCP_RETRY_MS    500
#define TCP_CONNECT_MS  5000
#define TCP_CLOSE_MS    1500
#define TCP_BACKLOG     4
#define TCP_LOCAL_PORT_BASE 49152

#define TCP_FLAG_FIN 0x0001
#define TCP_FLAG_SYN 0x0002
#define TCP_FLAG_RST 0x0004
#define TCP_FLAG_PSH 0x0008
#define TCP_FLAG_ACK 0x0010

#define TCP_CLOSED       0
#define TCP_LISTEN       1
#define TCP_SYN_SENT     2
#define TCP_SYN_RECEIVED 3
#define TCP_ESTABLISHED  4
#define TCP_FIN_WAIT1    5
#define TCP_FIN_WAIT2    6
#define TCP_CLOSE_WAIT   7
#define TCP_LAST_ACK     8
#define TCP_TIME_WAIT    9

#define TCP_EAGAIN      -11

static inline u16 rd16(const u8 *p) {
    return (u16)(((u16)p[0] << 8) | p[1]);
}
static inline u32 rd32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) |
           ((u32)p[2] << 8) | p[3];
}
static inline void wr16(u8 *p, u16 v) {
    p[0] = (u8)(v >> 8); p[1] = (u8)v;
}
static inline void wr32(u8 *p, u32 v) {
    p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16);
    p[2] = (u8)(v >> 8); p[3] = (u8)v;
}

struct tcp_sock {
    int used;
    int state;
    int listener;
    u16 local_port;
    u16 remote_port;
    u32 remote_ip;

    u32 iss;
    u32 snd_una;
    u32 snd_nxt;
    u32 rcv_nxt;

    u8 rx[TCP_RX_SIZE];
    u32 rx_len;

    u8 unacked_data[TCP_TX_SIZE];
    u32 unacked_seq;
    u16 unacked_len;
    u16 unacked_flags;
    int unacked;
    u64 unacked_at;
    u64 last_tx;

    int connect_result;
    int close_result;
    u64 deadline;

    int accept_q[TCP_BACKLOG];
    int accept_head;
    int accept_count;

    int eof;
};

static struct tcp_sock sockets[TCP_MAX_SOCKETS];
static u16 next_ephemeral = TCP_LOCAL_PORT_BASE;

static u64 now_ms(void) {
    return (timer_ticks() * 1000ULL) / timer_freq();
}

static int valid_sock(int s) {
    return s >= 0 && s < TCP_MAX_SOCKETS && sockets[s].used;
}

static u32 make_iss(u32 remote, u16 local, u16 rport) {
    u64 t = timer_ticks();
    u32 x = (u32)t * 1103515245u + 12345u;
    x ^= g_net.ip * 2654435761u;
    x ^= remote;
    x ^= ((u32)local << 16) | rport;
    return x;
}

static struct tcp_sock *find_socket(u32 src_ip, u16 src_port,
                                    u16 dst_port, int allow_listen) {
    for (int i = 0; i < TCP_MAX_SOCKETS; i++) {
        struct tcp_sock *s = &sockets[i];
        if (!s->used) continue;
        if (s->local_port != dst_port) continue;
        if (s->state == TCP_LISTEN && allow_listen) return s;
        if (s->remote_ip == src_ip && s->remote_port == src_port)
            return s;
    }
    return NULL;
}

static int sock_index(struct tcp_sock *sock) {
    if (!sock) return -1;
    return (int)(sock - sockets);
}

static u16 tcp_checksum(u32 src_ip, u32 dst_ip, const u8 *seg, u16 len) {
    u8 pseudo[12];
    u8 tmp[12 + 1460];
    if ((u32)len + 12 > sizeof(tmp)) return 0;
    wr32(pseudo + 0, src_ip);
    wr32(pseudo + 4, dst_ip);
    pseudo[8] = 0;
    pseudo[9] = NET_IP_PROTO_TCP;
    wr16(pseudo + 10, len);
    kmemcpy(tmp, pseudo, sizeof(pseudo));
    kmemcpy(tmp + sizeof(pseudo), seg, len);
    return (u16)net_checksum(tmp, (u16)(12 + len));
}

static int tx_segment(struct tcp_sock *s, u32 seq, u32 ack,
                      u16 flags, const void *data, u16 len,
                      int remember) {
    u8 seg[20 + TCP_MSS];
    if (!s || len > TCP_MSS) return -1;

    kmemset(seg, 0, sizeof(seg));
    wr16(seg + 0, s->local_port);
    wr16(seg + 2, s->remote_port);
    wr32(seg + 4, seq);
    wr32(seg + 8, ack);
    wr16(seg + 12, (u16)((5u << 12) | flags));
    wr16(seg + 14, TCP_WINDOW);
    wr16(seg + 16, 0);
    wr16(seg + 18, 0);
    if (len && data) kmemcpy(seg + 20, data, len);

    wr16(seg + 16, tcp_checksum(g_net.ip, s->remote_ip, seg, (u16)(20 + len)));
    if (ip_send(s->remote_ip, NET_IP_PROTO_TCP, seg, (u16)(20 + len)) != 0)
        return -1;

    s->last_tx = now_ms();
    if (remember) {
        s->unacked = 1;
        s->unacked_seq = seq;
        s->unacked_len = (u16)(len + ((flags & TCP_FLAG_SYN) ? 1 : 0) +
                                ((flags & TCP_FLAG_FIN) ? 1 : 0));
        s->unacked_flags = flags;
        if (len) kmemcpy(s->unacked_data, data, len);
        s->unacked_at = now_ms();
    }
    return 0;
}

static void tx_ack(struct tcp_sock *s) {
    if (!s || !s->remote_ip) return;
    (void)tx_segment(s, s->snd_nxt, s->rcv_nxt, TCP_FLAG_ACK, NULL, 0, 0);
}

static int tx_syn(struct tcp_sock *s) {
    u32 seq = s->snd_nxt;
    if (tx_segment(s, seq, 0, TCP_FLAG_SYN, NULL, 0, 1) != 0)
        return -1;
    s->snd_nxt = seq + 1;
    return 0;
}

static int tx_synack(struct tcp_sock *s) {
    u32 seq = s->snd_nxt;
    if (tx_segment(s, seq, s->rcv_nxt, TCP_FLAG_SYN | TCP_FLAG_ACK,
                   NULL, 0, 1) != 0)
        return -1;
    s->snd_nxt = seq + 1;
    return 0;
}

static int tx_fin(struct tcp_sock *s) {
    u32 seq = s->snd_nxt;
    if (tx_segment(s, seq, s->rcv_nxt, TCP_FLAG_FIN | TCP_FLAG_ACK,
                   NULL, 0, 1) != 0)
        return -1;
    s->snd_nxt = seq + 1;
    return 0;
}

static void mark_ack(struct tcp_sock *s, u32 ack) {
    if (!s || !s->unacked) return;
    u32 end = s->unacked_seq + s->unacked_len;
    if (ack >= end && ack <= s->snd_nxt) {
        s->unacked = 0;
        s->snd_una = ack;
    }

    if (s->state == TCP_FIN_WAIT1 && !s->unacked)
        s->state = TCP_FIN_WAIT2;
    else if (s->state == TCP_LAST_ACK && !s->unacked)
        s->state = TCP_CLOSED;
}

static void accept_enqueue(int listener_idx, int child_idx) {
    if (listener_idx < 0 || listener_idx >= TCP_MAX_SOCKETS) return;
    struct tcp_sock *l = &sockets[listener_idx];
    if (!l->used || l->state != TCP_LISTEN) return;
    if (l->accept_count >= TCP_BACKLOG) return;
    int slot = (l->accept_head + l->accept_count) % TCP_BACKLOG;
    l->accept_q[slot] = child_idx;
    l->accept_count++;
}

static void tcp_handle(const u8 *pkt, u16 plen, u32 src_ip, u32 dst_ip) {
    if (plen < 20 || plen > 1460) return;
    u8 data_off = (u8)(pkt[12] >> 4);
    u16 hlen = (u16)(data_off * 4);
    if (hlen < 20 || hlen > plen) return;
    if (tcp_checksum(src_ip, dst_ip, pkt, plen) != 0) return;

    u16 src_port = rd16(pkt + 0);
    u16 dst_port = rd16(pkt + 2);
    u32 seq = rd32(pkt + 4);
    u32 ack = rd32(pkt + 8);
    u16 flags = (u16)(rd16(pkt + 12) & 0x01FF);
    u16 paylen = (u16)(plen - hlen);
    const u8 *payload = pkt + hlen;

    struct tcp_sock *s = find_socket(src_ip, src_port, dst_port, 0);
    if (!s) {
        s = find_socket(src_ip, src_port, dst_port, 1);
        if (s && s->state == TCP_LISTEN && (flags & TCP_FLAG_SYN)) {
            int child_idx = -1;
            for (int i = 0; i < TCP_MAX_SOCKETS; i++)
                if (!sockets[i].used) { child_idx = i; break; }
            if (child_idx < 0) return;

            struct tcp_sock *c = &sockets[child_idx];
            kmemset(c, 0, sizeof(*c));
            c->used = 1;
            c->state = TCP_SYN_RECEIVED;
            c->listener = sock_index(s);
            c->local_port = dst_port;
            c->remote_port = src_port;
            c->remote_ip = src_ip;
            c->iss = make_iss(src_ip, dst_port, src_port);
            c->snd_una = c->iss;
            c->snd_nxt = c->iss;
            c->rcv_nxt = seq + 1;
            c->connect_result = -1;
            if (tx_synack(c) != 0) {
                kmemset(c, 0, sizeof(*c));
                return;
            }
            process_wake_blocked();
        }
        return;
    }

    if (flags & TCP_FLAG_RST) {
        s->connect_result = -1;
        s->close_result = -1;
        s->state = TCP_CLOSED;
        s->unacked = 0;
        process_wake_blocked();
        return;
    }

    if (s->state == TCP_SYN_SENT) {
        if ((flags & (TCP_FLAG_SYN | TCP_FLAG_ACK)) == (TCP_FLAG_SYN | TCP_FLAG_ACK) &&
            ack == s->snd_nxt) {
            mark_ack(s, ack);
            s->rcv_nxt = seq + 1;
            s->state = TCP_ESTABLISHED;
            s->connect_result = 0;
            tx_ack(s);
            process_wake_blocked();
        }
        return;
    }

    if (s->state == TCP_SYN_RECEIVED) {
        if ((flags & TCP_FLAG_ACK) && ack == s->snd_nxt) {
            mark_ack(s, ack);
            s->state = TCP_ESTABLISHED;
            s->connect_result = 0;
            if (s->listener >= 0) accept_enqueue(s->listener, sock_index(s));
            process_wake_blocked();
        }
        if (flags & TCP_FLAG_ACK) tx_ack(s);
    }

    if (flags & TCP_FLAG_ACK)
        mark_ack(s, ack);

    if (paylen && (s->state == TCP_ESTABLISHED || s->state == TCP_CLOSE_WAIT)) {
        if (seq == s->rcv_nxt) {
            u32 room = TCP_RX_SIZE - s->rx_len;
            u32 n = paylen < room ? paylen : room;
            if (n) {
                kmemcpy(s->rx + s->rx_len, payload, n);
                s->rx_len += n;
                s->rcv_nxt += n;
                tx_ack(s);
                process_wake_blocked();
            }
        } else {
            tx_ack(s); /* duplicate/out-of-order: repeat our current ACK */
        }
    }

    if (flags & TCP_FLAG_FIN) {
        u32 fin_seq = seq + paylen;
        if (fin_seq == s->rcv_nxt) {
            s->rcv_nxt++;
            tx_ack(s);
            if (s->state == TCP_FIN_WAIT1 || s->state == TCP_FIN_WAIT2)
                s->state = TCP_TIME_WAIT;
            else if (s->state == TCP_ESTABLISHED)
                s->state = TCP_CLOSE_WAIT;
            else if (s->state == TCP_SYN_RECEIVED)
                s->state = TCP_CLOSE_WAIT;
            process_wake_blocked();
        } else {
            tx_ack(s);
        }
    }
}

int tcp_socket(int domain, int type, int protocol) {
    (void)protocol;
    if (domain != PINEX_AF_INET || type != PINEX_SOCK_STREAM) return -1;
    for (int i = 0; i < TCP_MAX_SOCKETS; i++) {
        if (!sockets[i].used) {
            kmemset(&sockets[i], 0, sizeof(sockets[i]));
            sockets[i].used = 1;
            sockets[i].state = TCP_CLOSED;
            sockets[i].listener = -1;
            return i;
        }
    }
    return -1;
}

int tcp_listen(int sock, u16 port) {
    if (!valid_sock(sock) || port == 0) return -1;
    struct tcp_sock *s = &sockets[sock];
    if (s->state != TCP_CLOSED) return -1;
    s->local_port = port;
    s->remote_ip = 0;
    s->remote_port = 0;
    s->state = TCP_LISTEN;
    s->accept_head = 0;
    s->accept_count = 0;
    return 0;
}

int tcp_accept(int sock) {
    if (!valid_sock(sock) || sockets[sock].state != TCP_LISTEN) return -1;
    struct tcp_sock *l = &sockets[sock];
    for (;;) {
        if (l->accept_count > 0) {
            int idx = l->accept_q[l->accept_head];
            l->accept_head = (l->accept_head + 1) % TCP_BACKLOG;
            l->accept_count--;
            if (valid_sock(idx) && sockets[idx].state == TCP_ESTABLISHED)
                return idx;
            continue;
        }
        process_yield();
        if (!valid_sock(sock) || sockets[sock].state != TCP_LISTEN) return -1;
    }
}

int tcp_connect(int sock, u32 dst_ip, u16 dst_port) {
    if (!valid_sock(sock) || dst_ip == 0 || dst_port == 0) return -1;
    struct tcp_sock *s = &sockets[sock];
    if (s->state != TCP_CLOSED) return -1;

    int attempts = 0;
    while (attempts++ < TCP_MAX_SOCKETS * 2) {
        u16 p = next_ephemeral++;
        if (next_ephemeral < TCP_LOCAL_PORT_BASE || next_ephemeral > 65500)
            next_ephemeral = TCP_LOCAL_PORT_BASE;
        if (!find_socket(dst_ip, dst_port, p, 0)) {
            s->local_port = p;
            break;
        }
    }
    if (!s->local_port) return -1;

    s->remote_ip = dst_ip;
    s->remote_port = dst_port;
    s->iss = make_iss(dst_ip, s->local_port, dst_port);
    s->snd_una = s->iss;
    s->snd_nxt = s->iss;
    s->rcv_nxt = 0;
    s->connect_result = -2;
    s->state = TCP_SYN_SENT;
    s->deadline = now_ms() + TCP_CONNECT_MS;

    (void)tx_syn(s);

    while (s->state == TCP_SYN_SENT) {
        if (now_ms() >= s->deadline) {
            s->state = TCP_CLOSED;
            s->connect_result = -1;
            s->unacked = 0;
            return -1;
        }
        process_yield();
    }
    return s->connect_result == 0 ? 0 : -1;
}

int tcp_send(int sock, const void *buf, u32 len) {
    if (!valid_sock(sock) || !buf || len == 0) return 0;
    struct tcp_sock *s = &sockets[sock];
    if (s->state != TCP_ESTABLISHED && s->state != TCP_CLOSE_WAIT) return -1;
    if (len > TCP_MSS) len = TCP_MSS;

    while (s->unacked) {
        process_yield();
        if (!valid_sock(sock)) return -1;
        if (s->state != TCP_ESTABLISHED && s->state != TCP_CLOSE_WAIT) return -1;
    }

    if (tx_segment(s, s->snd_nxt, s->rcv_nxt, TCP_FLAG_ACK | TCP_FLAG_PSH,
                   buf, (u16)len, 1) != 0)
        return -1;
    s->snd_nxt += len;
    return (int)len;
}

int tcp_recv(int sock, void *buf, u32 len) {
    if (!valid_sock(sock) || !buf || len == 0) return 0;
    struct tcp_sock *s = &sockets[sock];

    while (s->rx_len == 0) {
        if (s->state == TCP_CLOSE_WAIT || s->state == TCP_CLOSED ||
            s->state == TCP_TIME_WAIT)
            return 0;
        process_yield();
        if (!valid_sock(sock)) return -1;
    }

    u32 n = len < s->rx_len ? len : s->rx_len;
    kmemcpy(buf, s->rx, n);
    for (u32 i = n; i < s->rx_len; i++)
        s->rx[i - n] = s->rx[i];
    s->rx_len -= n;
    return (int)n;
}

int tcp_close(int sock) {
    if (!valid_sock(sock)) return -1;
    struct tcp_sock *s = &sockets[sock];
    if (s->state == TCP_CLOSED || s->state == TCP_TIME_WAIT) {
        s->used = 0;
        return 0;
    }
    if (s->state == TCP_LISTEN) {
        s->used = 0;
        return 0;
    }
    if (s->unacked) return 0;

    if (s->state == TCP_ESTABLISHED || s->state == TCP_CLOSE_WAIT) {
        if (tx_fin(s) != 0) return -1;
        s->state = (s->state == TCP_ESTABLISHED) ? TCP_FIN_WAIT1 : TCP_LAST_ACK;
        s->deadline = now_ms() + TCP_CLOSE_MS;
        return 0;
    }
    return 0;
}

static void retransmit(struct tcp_sock *s) {
    if (!s || !s->unacked || !s->used) return;
    if (tx_segment(s, s->unacked_seq,
                   s->rcv_nxt,
                   s->unacked_flags,
                   s->unacked_len > 0 && !(s->unacked_flags & (TCP_FLAG_SYN | TCP_FLAG_FIN))
                       ? s->unacked_data : NULL,
                   (u16)(s->unacked_len - ((s->unacked_flags & TCP_FLAG_SYN) ? 1 : 0) -
                                     ((s->unacked_flags & TCP_FLAG_FIN) ? 1 : 0)),
                   0) == 0) {
        s->unacked_at = now_ms();
    }
}

void tcp_poll(void) {
    u64 now = now_ms();
    for (int i = 0; i < TCP_MAX_SOCKETS; i++) {
        struct tcp_sock *s = &sockets[i];
        if (!s->used) continue;

        if (s->unacked && now - s->unacked_at >= TCP_RETRY_MS)
            retransmit(s);

        if (s->state == TCP_SYN_SENT && !s->unacked && now - s->last_tx >= TCP_RETRY_MS)
            (void)tx_syn(s);
        else if (s->state == TCP_SYN_RECEIVED && !s->unacked && now - s->last_tx >= TCP_RETRY_MS)
            (void)tx_synack(s);

        if ((s->state == TCP_FIN_WAIT1 || s->state == TCP_LAST_ACK ||
             s->state == TCP_TIME_WAIT) && s->deadline && now >= s->deadline) {
            s->state = TCP_CLOSED;
            s->used = 0;
            s->unacked = 0;
        }
    }
}

/* Ethernet/IP layer calls this for TCP packets. */
void tcp_handle_ipv4(const u8 *payload, u16 len, u32 src_ip, u32 dst_ip) {
    tcp_handle(payload, len, src_ip, dst_ip);
}
