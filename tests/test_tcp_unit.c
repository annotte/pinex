extern int printf(const char *, ...);
extern int puts(const char *);

#define timer_ticks test_timer_ticks
#define timer_freq test_timer_freq
#define process_yield test_process_yield
#define process_wake_blocked test_process_wake_blocked
#define ip_send test_ip_send
#define net_checksum test_net_checksum

#include "kernel/net/tcp.c"

#undef timer_ticks
#undef timer_freq
#undef process_yield
#undef process_wake_blocked
#undef ip_send
#undef net_checksum

net_config_t g_net;
static u64 fake_ticks = 0;
static u8 txbuf[1600];
static u16 txlen = 0;
static u32 txcount = 0;

u64 test_timer_ticks(void) { return fake_ticks; }
u32 test_timer_freq(void) { return 1000; }
void test_process_yield(void) { fake_ticks++; }
void test_process_wake_blocked(void) {}
int test_memcmp(const void *a,const void *b,unsigned long n) { const u8 *x=a,*y=b; for(unsigned long i=0;i<n;i++) if(x[i]!=y[i]) return (int)x[i]-(int)y[i]; return 0; }

u32 test_net_checksum(const void *data, u16 len) {
    const u8 *p = (const u8*)data;
    u32 sum = 0;
    for (u16 i = 0; i + 1 < len; i += 2) sum += ((u32)p[i] << 8) | p[i+1];
    if (len & 1) sum += (u32)p[len-1] << 8;
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    return (u16)~sum;
}

int test_ip_send(u32 dst_ip, u8 proto, const void *payload, u16 len) {
    (void)dst_ip;
    if (proto != NET_IP_PROTO_TCP || len > sizeof(txbuf)) return -1;
    kmemcpy(txbuf, payload, len); txlen=len; txcount++; return 0;
}

static void wr16t(u8 *p, u16 v) { p[0]=(u8)(v>>8); p[1]=(u8)v; }
static void wr32t(u8 *p, u32 v) { p[0]=(u8)(v>>24); p[1]=(u8)(v>>16); p[2]=(u8)(v>>8); p[3]=(u8)v; }
static u32 peer_checksum(const u8 *seg, u16 len, u32 src, u32 dst) {
    u8 pseudo[12+1460];
    wr32t(pseudo,src); wr32t(pseudo+4,dst); pseudo[8]=0; pseudo[9]=6; wr16t(pseudo+10,len);
    kmemcpy(pseudo+12,seg,len);
    return test_net_checksum(pseudo,(u16)(12+len));
}
static u8 peer_seg(u8 *out, u32 src_ip, u32 dst_ip, u16 sport, u16 dport,
                   u32 seq, u32 ack, u16 flags, const void *data, u16 len) {
    kmemset(out,0,20+len);
    wr16t(out,sport); wr16t(out+2,dport); wr32t(out+4,seq); wr32t(out+8,ack);
    wr16t(out+12,(u16)((5u<<12)|flags)); wr16t(out+14,8192); wr16t(out+16,0); wr16t(out+18,0);
    if(len) kmemcpy(out+20,data,len);
    wr16t(out+16,(u16)peer_checksum(out,(u16)(20+len),src_ip,dst_ip));
    return (u8)(20+len);
}
static int same(const void *a,const void *b,u16 n) { return test_memcmp(a,b,n)==0; }

int main(void) {
    kmemset(&g_net,0,sizeof(g_net)); g_net.ip=0x0A00020F;
    int s=tcp_socket(PINEX_AF_INET,PINEX_SOCK_STREAM,0); if(s<0){puts("FAIL socket");return 1;}
    struct tcp_sock *sock=&sockets[s];
    sock->local_port=40000; sock->remote_port=80; sock->remote_ip=0x0A000202;
    sock->iss=1000; sock->snd_una=1000; sock->snd_nxt=1000; sock->state=TCP_SYN_SENT;
    if(tx_syn(sock)<0 || txlen!=20 || !(rd16(txbuf+12)&TCP_FLAG_SYN) || sock->snd_nxt!=1001){puts("FAIL SYN");return 2;}
    u8 seg[1600]; u8 n=peer_seg(seg,sock->remote_ip,g_net.ip,80,40000,5000,1001,TCP_FLAG_SYN|TCP_FLAG_ACK,0,0);
    tcp_handle_ipv4(seg,n,sock->remote_ip,g_net.ip);
    if(sock->state!=TCP_ESTABLISHED || sock->rcv_nxt!=5001 || sock->unacked){puts("FAIL handshake");return 3;}
    const char msg[]="hello";
    if(tcp_send(s,msg,5)!=5 || sock->snd_nxt!=1006 || !sock->unacked){puts("FAIL send");return 4;}
    n=peer_seg(seg,sock->remote_ip,g_net.ip,80,40000,sock->rcv_nxt,sock->snd_nxt,TCP_FLAG_ACK,0,0); tcp_handle_ipv4(seg,n,sock->remote_ip,g_net.ip);
    if(sock->unacked){puts("FAIL ACK");return 5;}
    const char reply[]="world";
    n=peer_seg(seg,sock->remote_ip,g_net.ip,80,40000,sock->rcv_nxt,sock->snd_nxt,TCP_FLAG_ACK|TCP_FLAG_PSH,reply,5); tcp_handle_ipv4(seg,n,sock->remote_ip,g_net.ip);
    char got[8]={0}; if(tcp_recv(s,got,5)!=5 || !same(got,reply,5)){puts("FAIL recv");return 6;}
    n=peer_seg(seg,sock->remote_ip,g_net.ip,80,40000,sock->rcv_nxt,sock->snd_nxt,TCP_FLAG_ACK|TCP_FLAG_FIN,0,0); tcp_handle_ipv4(seg,n,sock->remote_ip,g_net.ip);
    if(sock->state!=TCP_CLOSE_WAIT){puts("FAIL FIN");return 7;}

    int listener=tcp_socket(PINEX_AF_INET,PINEX_SOCK_STREAM,0);
    if(listener<0 || tcp_listen(listener,8080)<0){puts("FAIL listen");return 8;}
    txcount=0;
    n=peer_seg(seg,0x0A000202,g_net.ip,50000,8080,7000,0,TCP_FLAG_SYN,0,0);
    tcp_handle_ipv4(seg,n,0x0A000202,g_net.ip);
    int child=-1;
    for(int i=0;i<TCP_MAX_SOCKETS;i++) if(i!=listener && sockets[i].used && sockets[i].listener==listener){child=i;break;}
    if(child<0 || sockets[child].state!=TCP_SYN_RECEIVED){puts("FAIL passive SYN");return 9;}
    struct tcp_sock *cs=&sockets[child];
    n=peer_seg(seg,0x0A000202,g_net.ip,50000,8080,7001,cs->snd_nxt,TCP_FLAG_ACK,0,0);
    tcp_handle_ipv4(seg,n,0x0A000202,g_net.ip);
    int accepted=tcp_accept(listener);
    if(accepted!=child || sockets[accepted].state!=TCP_ESTABLISHED){puts("FAIL accept");return 10;}

    printf("TCP unit regression: PASS (active/passive handshake, data, FIN), tx=%lu\n",(unsigned long)txcount);
    return 0;
}
