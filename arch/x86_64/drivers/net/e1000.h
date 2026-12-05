#ifndef E1000_H
#define E1000_H

#include <types.h>

#define E1000_NUM_DESC     32
#define E1000_RX_BUF_SIZE  2048
#define E1000_TX_BUF_SIZE  2048

/* ---- MMIO registers ---- */
#define E1000_CTRL      0x0000
#define E1000_STATUS    0x0008
#define E1000_EERD      0x0014
#define E1000_MDIC      0x0020
#define E1000_ICR       0x00C0
#define E1000_IMR       0x00D0
#define E1000_RCTL      0x0100
#define E1000_TCTL      0x0400
#define E1000_TIPG      0x0410
#define E1000_RDBAL     0x2800
#define E1000_RDBAH     0x2804
#define E1000_RDLEN     0x2808
#define E1000_RDH       0x2810
#define E1000_RDT       0x2818
#define E1000_RXDCTL0   0x2828
#define E1000_TDBAL     0x3800
#define E1000_TDBAH     0x3804
#define E1000_TDLEN     0x3808
#define E1000_TDH       0x3810
#define E1000_TDT       0x3818
#define E1000_MTA       0x5200
#define E1000_RAL       0x5400
#define E1000_RAH       0x5404

/* ---- CTRL bits ---- */
#define E1000_CTRL_FD      (1u << 0)
#define E1000_CTRL_SPD_1000 (1u << 3)
#define E1000_CTRL_SPD_100 (1u << 4)
#define E1000_CTRL_ASDE    (1u << 5)
#define E1000_CTRL_SLU     (1u << 6)
#define E1000_CTRL_RST     (1u << 26)
#define E1000_CTRL_PHY_RST (1u << 31)

/* ---- STATUS bits ---- */
#define E1000_STATUS_FD     (1u << 0)
#define E1000_STATUS_LU     (1u << 1)
#define E1000_STATUS_SPEED_MASK (0x00000C00)

/* ---- RCTL bits ---- */
#define E1000_RCTL_EN       (1u << 1)
#define E1000_RCTL_SBP      (1u << 2)
#define E1000_RCTL_UPE      (1u << 3)
#define E1000_RCTL_MPE      (1u << 4)
#define E1000_RCTL_BAM      (1u << 15)
#define E1000_RCTL_SECRC    (1u << 26)

/* ---- TCTL bits ---- */
#define E1000_TCTL_EN       (1u << 1)
#define E1000_TCTL_PSP      (1u << 3)
#define E1000_TCTL_CT_SHIFT 4
#define E1000_TCTL_COLD_SHIFT 12

/* ---- RXDCTL (e1000e) ---- */
#define E1000_RXDCTL_QUEUE_ENABLE (1u << 25)

/* ---- RAH: address valid bit ---- */
#define E1000_RAH_AV       (1u << 31)

/* ---- RX descriptor ---- */
#define E1000_RXD_STAT_DD  0x01
#define E1000_RXD_STAT_EOP 0x02
#define E1000_RXD_ERR_CE   0x01

/* Legacy (e1000) descriptors: 16 bytes, 64-bit buffer address. */
typedef struct __attribute__((packed)) {
    u64 addr;        /* buffer_addr */
    u16 length;
    u16 checksum;
    u8  status;
    u8  errors;
    u16 special;
} e1000_rx_desc_t;

/* ---- TX descriptor ---- */
#define E1000_TXD_CMD_EOP  0x01
#define E1000_TXD_CMD_IFCS 0x02
#define E1000_TXD_CMD_RS   0x08
#define E1000_TXD_STAT_DD  0x01

typedef struct __attribute__((packed)) {
    u64 addr;        /* buffer_addr */
    u16 length;
    u8  cso;
    u8  cmd;
    u8  status;
    u8  css;
    u16 special;
} e1000_tx_desc_t;

/* ---- driver API ---- */
int         e1000_init(void);
void        e1000_rx_poll(void);
int         e1000_transmit(const void *data, u16 len);
int         e1000_link_up(void);
const u8   *e1000_mac(void);
void        e1000_set_rx_cb(void (*cb)(const u8 *, u16));
void        e1000_get_stats(u64 *rx_pkts, u64 *tx_pkts, u64 *rx_bytes, u64 *tx_bytes);

#endif
