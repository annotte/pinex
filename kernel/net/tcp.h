#ifndef PINEX_TCP_H
#define PINEX_TCP_H

#include <types.h>

int tcp_socket(int domain, int type, int protocol);
int tcp_connect(int sock, u32 dst_ip, u16 dst_port);
int tcp_send(int sock, const void *buf, u32 len);
int tcp_recv(int sock, void *buf, u32 len);
int tcp_close(int sock);
int tcp_listen(int sock, u16 port);
int tcp_accept(int sock);
void tcp_poll(void);

#endif
