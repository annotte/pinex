#ifndef XHCI_H
#define XHCI_H

#include <types.h>

#define XHCI_CAPLENGTH     0x00  
#define XHCI_HCIVERSION    0x02  
#define XHCI_HCSPARAMS1    0x04  
#define XHCI_HCSPARAMS2    0x08  
#define XHCI_HCSPARAMS3    0x0C  
#define XHCI_HCCPARAMS1    0x10  
#define XHCI_DBOFF         0x14  
#define XHCI_RTSOFF        0x18  

#define XHCI_HCS1_MAX_SLOTS(n)   (((n) >> 0)  & 0xFF)
#define XHCI_HCS1_MAX_INTRS(n)   (((n) >> 8)  & 0x7FF)
#define XHCI_HCS1_MAX_PORTS(n)   (((n) >> 24) & 0xFF)

#define XHCI_HCS2_IST(n)         (((n) >> 0)  & 0x0F)
#define XHCI_HCS2_ERST_MAX(n)    (((n) >> 4)  & 0x0F)
#define XHCI_HCS2_MAX_SCR(n)     (((((n) >> 27) & 0x1F) << 5) | (((n) >> 21) & 0x1F))
#define XHCI_HCS2_SPR(n)         (((n) >> 26) & 0x01)

#define XHCI_HCC1_64BIT(n)       (((n) >> 0)  & 0x01)
#define XHCI_HCC1_BW(n)          (((n) >> 1)  & 0x01)
#define XHCI_HCC1_CEC(n)         (((n) >> 2)  & 0x01)
#define XHCI_HCC1_CSZ(n)         (((n) >> 7)  & 0x01)
#define XHCI_HCC1_ECT(n)         (((n) >> 16) & 0x01)
#define XHCI_HCC1_XECP(n)        (((n) >> 16) & 0xFFFF)

#define XHCI_USBCMD      0x00  
#define XHCI_USBSTS      0x04  
#define XHCI_PAGESIZE    0x08  
#define XHCI_DNCTRL      0x14  
#define XHCI_CRCR        0x18  
#define XHCI_DCBAAP      0x30  
#define XHCI_CONFIG      0x38  
#define XHCI_PORTSC(n)   (0x400 + (n) * 16) 

#define XHCI_IMAN        0x20
#define XHCI_IMOD        0x24
#define XHCI_ERSTSZ      0x28
#define XHCI_ERSTBA      0x30
#define XHCI_ERDP        0x38

#define XHCI_CMD_RUN         (1 << 0)
#define XHCI_CMD_HCRST       (1 << 1)
#define XHCI_CMD_INTE        (1 << 2)
#define XHCI_CMD_HSEE        (1 << 3)
#define XHCI_CMD_LHCRST      (1 << 7)
#define XHCI_CMD_CSS         (1 << 8)
#define XHCI_CMD_CRS         (1 << 9)
#define XHCI_CMD_EWE         (1 << 10)
#define XHCI_CMD_EU3S        (1 << 11)

#define XHCI_STS_HCH         (1 << 0)
#define XHCI_STS_HSE         (1 << 2)
#define XHCI_STS_EINT        (1 << 3)
#define XHCI_STS_PCD         (1 << 4)
#define XHCI_STS_SSS         (1 << 8)
#define XHCI_STS_RS          (1 << 9)
#define XHCI_STS_SRE         (1 << 10)
#define XHCI_STS_CNR         (1 << 11)
#define XHCI_STS_HCE         (1 << 12)

#define XHCI_PSC_CCS          (1 << 0)
#define XHCI_PSC_PED          (1 << 1)
#define XHCI_PSC_OCA          (1 << 3)
#define XHCI_PSC_PR            (1 << 4)
#define XHCI_PSC_PLS(n)      (((n) >> 5) & 0x0F)
#define XHCI_PSC_PP            (1 << 9)
#define XHCI_PSC_SPEED(n)     (((n) >> 10) & 0x0F)
#define XHCI_PSC_PIC(n)      (((n) >> 14) & 3)
#define XHCI_PSC_LWS           (1 << 16)
#define XHCI_PSC_CSC           (1 << 17)
#define XHCI_PSC_PEC           (1 << 18)
#define XHCI_PSC_WRC           (1 << 19)
#define XHCI_PSC_OCC           (1 << 20)
#define XHCI_PSC_PRC           (1 << 21)
#define XHCI_PSC_PLC           (1 << 22)
#define XHCI_PSC_CEC           (1 << 23)
#define XHCI_PSC_CAS           (1 << 24)
#define XHCI_PSC_WCE           (1 << 25)
#define XHCI_PSC_WDE           (1 << 26)
#define XHCI_PSC_WOE           (1 << 27)
#define XHCI_PSC_DR            (1 << 30)
#define XHCI_PSC_WPR           (1 << 31)

#pragma pack(push, 1)

typedef struct xhci_trb {
    u32 params[2];       
    u32 status;           
    u32 control;          
} xhci_trb_t;

#define XHCI_TRB_NORMAL       1
#define XHCI_TRB_SETUP        2
#define XHCI_TRB_DATA_STAGE   3
#define XHCI_TRB_STATUS       4
#define XHCI_TRB_ISOCH        5
#define XHCI_TRB_LINK         6
#define XHCI_TRB_ENABLE_SLOT  9
#define XHCI_TRB_ADDRESS_DEV  11
#define XHCI_TRB_CONFIG_EP    12
#define XHCI_TRB_EVAL_CTX     13
#define XHCI_TRB_RESET_EP     14
#define XHCI_TRB_CMD_NOOP     23
#define XHCI_TRB_TRANSFER_EV  32
#define XHCI_TRB_CMD_COMP_EV  33

#define XHCI_CC_SUCCESS       1
#define XHCI_CC_SHORT_PKT     13
#define XHCI_CC_TRB_ERROR     5
#define XHCI_CC_STALL         6

#define XHCI_TRB_TRT(n)       (((n) & 3) << 16)   
#define XHCI_TRB_C             (1 << 0)            
#define XHCI_TRB_TC            (1 << 1)            
#define XHCI_TRB_ENT           (1 << 2)            
#define XHCI_TRB_ISP           (1 << 2)            
#define XHCI_TRB_NS            (1 << 3)            
#define XHCI_TRB_CH            (1 << 4)            
#define XHCI_TRB_IOC           (1 << 5)            
#define XHCI_TRB_IDT           (1 << 6)            
#define XHCI_TRB_TYPE(n)      (((n) & 0x3F) << 10) 
#define XHCI_TRB_TYPE_GET(n)  (((n) >> 10) & 0x3F)

#define XHCI_TRB_SETUP_DIR_IN  (1 << 6)
#define XHCI_TRB_SETUP_DIR_OUT (0 << 6)
#define XHCI_TRB_SETUP_STALL   (1 << 5)
#define XHCI_TRB_SETUP_RQT(n) (((n) & 3) << 16)   

#define XHCI_TRB_DIR_IN        (1 << 16)
#define XHCI_TRB_DIR_OUT       (0 << 16)

#define XHCI_TRB_TR_LEN(n)     ((n) & 0x1FFFF)
#define XHCI_TRB_TD_SIZE(n)    (((n) & 0x1F) << 17)
#define XHCI_TRB_INTR_TARGET(n) (((n) & 0x3FF) << 22)
#define XHCI_TRB_TO_SLOT_ID(n)  (((n) >> 24) & 0xFF)
#define XHCI_TRB_TO_EP_ID(n)    (((n) >> 16) & 0x1F)
#define XHCI_TRB_LEN_GET(n)     ((n) & 0xFFFFFF)
#define XHCI_TRB_CC_GET(n)      (((n) >> 24) & 0xFF)
#define XHCI_TRB_SLOT_ID(n)     (((n) & 0xFF) << 24)

typedef struct xhci_slot_ctx {
    u32 dev_info;
    u32 dev_info2;
    u32 tt_info;
    u32 dev_state;
} xhci_slot_ctx_t;

typedef struct xhci_ep_ctx {
    u32 ep_info;
    u32 ep_info2;
    u64 deq;
    u32 tx_info;
} xhci_ep_ctx_t;

#define XHCI_CTX_SIZE(hcc)  ((hcc) & 1 ? 64 : 32)

#define XHCI_SLOT_SPEED(n)      (((n) & 0x0F) << 20)
#define XHCI_SLOT_ROUTE(n)      ((n) & 0x1FFFFF)
#define XHCI_SLOT_LAST_CTX(n)   (((n) & 0x1F) << 27)
#define XHCI_SLOT_PORT(n)       (((n) & 0xFF) << 16)
#define XHCI_SLOT_TT_SLOT(n)    (((n) & 0xFF) << 0)
#define XHCI_SLOT_TT_PORT(n)    (((n) & 0xFF) << 8)
#define XHCI_SLOT_DEV_ADDR(n)   ((n) & 0xFF)
#define XHCI_SLOT_STATE(n)      (((n) & 0x1F) << 27)

#define XHCI_SLOT_FLAG          (1 << 0)
#define XHCI_EP0_FLAG           (1 << 1)

#define XHCI_EP_STATE(n)        ((n) & 0x07)
#define XHCI_EP_MULT(n)         (((n) & 0x03) << 8)
#define XHCI_EP_INTERVAL(n)     (((n) & 0xFF) << 16)
#define XHCI_EP_CERR(n)         (((n) & 0x03) << 1)
#define XHCI_EP_TYPE(n)         (((n) & 0x07) << 3)
#define XHCI_EP_MAX_BURST(n)    (((n) & 0xFF) << 8)
#define XHCI_EP_MAX_PKT(n)      (((n) & 0xFFFF) << 16)
#define XHCI_EP_DCS              (1 << 0)
#define XHCI_EP_AVG_TRB_LEN(n)  ((n) & 0xFFFF)

#define XHCI_EP_TYPE_ISOCH_OUT   1
#define XHCI_EP_TYPE_BULK_OUT    2
#define XHCI_EP_TYPE_INT_OUT     3
#define XHCI_EP_TYPE_CTRL        4
#define XHCI_EP_TYPE_ISOCH_IN    5
#define XHCI_EP_TYPE_BULK_IN     6
#define XHCI_EP_TYPE_INT_IN      7

typedef struct xhci_input_ctx {
    u32 drop_flags;
    u32 add_flags;
    u32 rsvd[6];
} xhci_input_ctx_t;

typedef struct xhci_erst_entry {
    u32 seg_addr_low;
    u32 seg_addr_high;
    u32 seg_size;
    u32 reserved;
} xhci_erst_entry_t;

typedef struct xhci_event_trb {
    u64 buffer;
    u32 status;
    u32 control;
} xhci_event_trb_t;

typedef struct xhci_slot_state {
    bool used;
    u8 slot_id;
    u8 speed;
    void *out_ctx;      u64 out_ctx_phys;
    void *in_ctx;       u64 in_ctx_phys;
    xhci_trb_t *ep0_tr; u64 ep0_tr_phys;
    int ep0_enq;        u8 ep0_ccs;
    xhci_trb_t *int_tr; u64 int_tr_phys;
    int int_enq;        u8 int_ccs;
    bool ep_int_cfg;
    u8 int_ep_num;
    u8 int_interval;
    u16 int_mps;
    bool int_pending;
    u8 int_dci;
    u16 int_len;
    u64 int_ev_ptr;
    void *int_buf;      u64 int_buf_phys;
    /* Dedicated xHCI bulk endpoint rings for USB Mass Storage. */
    xhci_trb_t *bulk_in_tr;  u64 bulk_in_tr_phys;
    int bulk_in_enq;         u8 bulk_in_ccs;
    xhci_trb_t *bulk_out_tr; u64 bulk_out_tr_phys;
    int bulk_out_enq;        u8 bulk_out_ccs;
    void *bulk_buf;          u64 bulk_buf_phys;
    u16 bulk_in_mps;
    u16 bulk_out_mps;
    u8 bulk_in_dci;
    u8 bulk_out_dci;
    bool bulk_ep_cfg;
} xhci_slot_state_t;
#pragma pack(pop)

typedef struct xhci_priv {
    void *mmio_cap;
    void *mmio_op;
    void *mmio_doorbell;
    void *mmio_rt;

    u8 cap_len;
    u32 hcsparams1;
    u32 hcsparams2;
    u32 hccparams1;
    u32 db_off;
    u32 rt_off;
    int max_slots;
    int max_ports;
    bool is_64bit;
    bool csz;  

    
    u64 *dcbaa;     
    u64 dcbaa_phys;

    
    xhci_trb_t *cmd_ring;
    u64 cmd_ring_phys;
    int cmd_ring_size;
    int cmd_enq;    
    u8 cmd_ccs;    

    
    xhci_event_trb_t *evt_ring;
    u64 evt_ring_phys;
    int evt_ring_size;
    int evt_deq;
    u8 evt_ccs;    

    
    xhci_erst_entry_t *erst;
    u64 erst_phys;

    
    u64 *scratchpad;
    u64 scratchpad_array_phys;
    int num_scratchpad;

    
    xhci_slot_state_t slots[8];
} xhci_priv_t;

int xhci_probe(usb_hci_t *hc, pci_device_t *pci);
int xhci_init(usb_hci_t *hc);
int xhci_reset_port(usb_hci_t *hc, int port);
u8 xhci_port_speed(usb_hci_t *hc, int port);
int xhci_control_transfer(usb_device_t *dev, usb_setup_packet_t *setup, void *data, int len);
int xhci_bulk_transfer(usb_device_t *dev, int ep, void *data, int len, int toggle);

#endif
