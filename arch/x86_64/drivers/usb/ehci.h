#ifndef EHCI_H
#define EHCI_H

#include <types.h>

#define EHCI_CAPLENGTH       0x00  
#define EHCI_HCIVERSION      0x02  
#define EHCI_HCSPARAMS       0x04  
#define EHCI_HCCPARAMS       0x08  
#define EHCI_HCSP_PORTROUTE  0x0C  

#define EHCI_HCSP_NPORTS(n)      (((n) >> 0)  & 0x0F)
#define EHCI_HCSP_PPC(n)         (((n) >> 4)  & 0x01)
#define EHCI_HCSP_NCC(n)         (((n) >> 8)  & 0x0F)
#define EHCI_HCSP_NPCC(n)        (((n) >> 12) & 0x0F)
#define EHCI_HCSP_PRR(n)         (((n) >> 16) & 0x01)
#define EHCI_HCSP_PIND(n)        (((n) >> 24) & 0x0F)

#define EHCI_HCCP_64BIT(n)       (((n) >> 0)  & 0x01)
#define EHCI_HCCP_PFLF(n)        (((n) >> 1)  & 0x01)
#define EHCI_HCCP_ASPC(n)        (((n) >> 2)  & 0x01)
#define EHCI_HCCP_IST(n)         (((n) >> 4)  & 0x0F)
#define EHCI_HCCP_EECP(n)        (((n) >> 8)  & 0xFF)
#define EHCI_HCCP_IOFF(n)        (((n) >> 16) & 0xFF)

#define EHCI_USBCMD      0x00  
#define EHCI_USBSTS      0x04  
#define EHCI_USBINTR     0x08  
#define EHCI_FRINDEX     0x0C  
#define EHCI_CTRLDSSEG   0x10  
#define EHCI_PERIODICLIST 0x14 
#define EHCI_ASYNCLISTADDR 0x18 
#define EHCI_CONFIGFLAG  0x40  
#define EHCI_PORTSC(n)   (0x44 + (n) * 4) 

#define EHCI_CMD_RUN         (1 << 0)
#define EHCI_CMD_HCRESET     (1 << 1)
#define EHCI_CMD_ASYNC_EN    (1 << 5)
#define EHCI_CMD_PERIODIC_EN (1 << 4)
#define EHCI_CMD_THRESH(n)   (((n) & 3) << 2)
#define EHCI_CMD_IAAD         (1 << 6)
#define EHCI_CMD_ASPME        (1 << 7)
#define EHCI_CMD_ASPMC(n)    (((n) & 3) << 8)

#define EHCI_STS_RUN          (1 << 0)
#define EHCI_STS_HCH          (1 << 12)
#define EHCI_STS_RECLAIM      (1 << 2)
#define EHCI_STS_ASYNC        (1 << 15)
#define EHCI_STS_PERIODIC     (1 << 14)
#define EHCI_STS_SYS_ERROR    (1 << 12)
#define EHCI_STS_PORT_CHANGE  (1 << 2)
#define EHCI_STS_USBINT       (1 << 0)
#define EHCI_STS_ERRINT       (1 << 1)
#define EHCI_STS_FATAL        (1 << 5)

#define EHCI_PORTSC_CCS       (1 << 0)
#define EHCI_PORTSC_PE        (1 << 2)
#define EHCI_PORTSC_RESET     (1 << 8)
#define EHCI_PORTSC_OWNER     (1 << 13)
#define EHCI_PORTSC_PP        (1 << 12)
#define EHCI_PORTSC_LS(n)     (((n) >> 10) & 3)
#define EHCI_PORTSC_LINE0     (1 << 10)
#define EHCI_PORTSC_LINE1     (1 << 11)
#define EHCI_PORTSC_CSC       (1 << 1)
#define EHCI_PORTSC_PEC       (1 << 3)
#define EHCI_PORTSC_OCC       (1 << 5)
#define EHCI_PORTSC_FPR       (1 << 6)
#define EHCI_PORTSC_SUSPEND   (1 << 7)
#define EHCI_PORTSC_WOCC      (1 << 13)
#define EHCI_PORTSC_STS       (1 << 28)  
#define EHCI_PORTSC_PP1       (1 << 29)  

#pragma pack(push, 4)
typedef struct ehci_qh {
    u32 qhlp;              
    u32 ep_char;           
    u32 ep_cap;            
    u32 current_qtd;       
    
    u32 next_qtd;          
    u32 alt_next_qtd;      
    u32 token;             
    u32 buf[5];            
    
} ehci_qh_t;

typedef struct ehci_qtd {
    u32 next_qtd;          
    u32 alt_next_qtd;      
    u32 token;             
    u32 buf[5];            
    
} ehci_qtd_t;
#pragma pack(pop)

#define EHCI_QH1_DEV_ADDR(n)     ((n) & 0x7F)
#define EHCI_QH1_INACT(n)        (((n) & 1) << 7)
#define EHCI_QH1_EP_NUM(n)       (((n) & 0x0F) << 8)
#define EHCI_QH1_EPS(n)          (((n) & 3) << 12)  
#define EHCI_QH1_DTC             (1 << 14)
#define EHCI_QH1_HID             (1 << 15)
#define EHCI_QH1_RL(n)           (((n) & 0x0F) << 28)

#define EHCI_QH2_MAX_PKT(n)      ((n) & 0x7FF)
#define EHCI_QH2_NAK_RL(n)       (((n) & 0x0F) << 12)
#define EHCI_QH2_C_MULT(n)       (((n) & 3) << 30)

#define EHCI_QTD_PING         (1 << 0)
#define EHCI_QTD_SPLIT_X      (1 << 1)
#define EHCI_QTD_MISSED       (1 << 3)
#define EHCI_QTD_CERR(n)      (((n) & 3) << 10)
#define EHCI_QTD_PID(n)       (((n) & 3) << 8)  
#define EHCI_QTD_STS(n)       (((n) >> 0) & 0xFF)
#define EHCI_QTD_ACTIVE       (1 << 7)
#define EHCI_QTD_HALTED       (1 << 6)
#define EHCI_QTD_DATA_BUFERR  (1 << 5)
#define EHCI_QTD_BABBLE       (1 << 4)
#define EHCI_QTD_XACT_ERR     (1 << 3)
#define EHCI_QTD_MISSED_MICRO (1 << 2)
#define EHCI_QTD_SPLIT_X_STS  (1 << 1)
#define EHCI_QTD_PING_STS     (1 << 0)
#define EHCI_QTD_TOTAL_BYTES(n) (((n) & 0x7FFF) << 16)
#define EHCI_QTD_IOC          (1 << 15)
#define EHCI_QTD_C_PAGE(n)    (((n) & 7) << 12)
#define EHCI_QTD_TOGGLE       (1 << 14)

#define EHCI_QH_DEV_ADDR(n)   ((n) & 0x7F)
#define EHCI_QH_INACT(n)      (((n) & 1) << 7)
#define EHCI_QH_EP_NUM(n)     (((n) & 0x0F) << 8)
#define EHCI_QH_EPS(n)        (((n) & 3) << 12)  
#define EHCI_QH_DTC           (1 << 14)
#define EHCI_QH_HID           (1 << 15)
#define EHCI_QH_RL(n)         (((n) & 0x0F) << 28)

#define EHCI_QH_MAX_PKT(n)    ((n) & 0x7FF)
#define EHCI_QH_NAK_RL(n)     (((n) & 0x0F) << 12)
#define EHCI_QH_C_MULT(n)     (((n) & 3) << 30)
#define EHCI_QH_RL_CTR(n)     (((n) & 0x0F) << 28)

#define EHCI_LINK_TERM        (1 << 0)
#define EHCI_LINK_QH          (1 << 1)
#define EHCI_LINK_ITD         (1 << 2)
#define EHCI_LINK_SITD        (1 << 3)
#define EHCI_LINK_FSTN        (1 << 4)
#define EHCI_LINK_TYP(n)      (((n) & 7) << 1)

#define EHCI_PID_OUT   0
#define EHCI_PID_IN    1
#define EHCI_PID_SETUP 2

typedef struct ehci_priv {
    void *mmio_cap;          
    void *mmio_op;           
    u32 cap_len;
    u32 hcsparams;
    u32 hccparams;
    int num_ports;
    bool is_64bit;

    ehci_qh_t *async_qh;    
    u32 async_qh_phys;
} ehci_priv_t;

int ehci_probe(usb_hci_t *hc, pci_device_t *pci);
int ehci_init(usb_hci_t *hc);
int ehci_reset_port(usb_hci_t *hc, int port);
int ehci_port_speed(usb_hci_t *hc, int port);
bool ehci_port_use_companion(usb_hci_t *hc, int port);
int ehci_control_transfer(usb_device_t *dev, usb_setup_packet_t *setup, void *data, int len);
int ehci_bulk_transfer(usb_device_t *dev, int ep, void *data, int len, int toggle);

#endif
