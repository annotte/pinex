#include "usb_hci.h"
#include "ehci.h"
#include "../../include/io.h"
#include <mm.h>
#include <paging.h>
#include <vga.h>
#include <string.h>

#ifndef USB_DEBUG
#define e_dbg(...) ((void)0)
#define e_dbg_hex(v) ((void)0)
#else
static void e_dbg(const char *s) {
    while (*s) {
        int t = 100000;
        while (!(inb(0x3F8 + 5) & 0x20) && --t);
        if (t > 0) outb(0x3F8, *s);
        s++;
    }
}
static void e_dbg_hex(u64 v) {
    char buf[19]; buf[0]='0'; buf[1]='x';
    for (int i=15;i>=2;i--){u8 n=v&0xF;buf[i]=n<10?'0'+n:'a'+n-10;v>>=4;}
    buf[18]=0; e_dbg(buf);
}
#endif

static inline u32 ehci_readl(ehci_priv_t *ep, u32 reg) {
    return *(volatile u32*)(ep->mmio_op + reg);
}
static inline void ehci_writel(ehci_priv_t *ep, u32 reg, u32 val) {
    *(volatile u32*)(ep->mmio_op + reg) = val;
}
static inline u32 ehci_cap_readl(ehci_priv_t *ep, u32 reg) {
    return *(volatile u32*)(ep->mmio_cap + reg);
}

static void ehci_delay(void) {
    for (volatile int i = 0; i < 1000; i++);
}

static u64 ehci_alloc_dma(void **virt) {
    u64 phys = phys_alloc_page();
    if (!phys) return 0;
    *virt = PHYS_TO_VIRT(phys);
    kmemset(*virt, 0, 4096);
    return phys;
}

static void ehci_free_dma(u64 phys) {
    if (phys) phys_free_page(phys);
}

static void ehci_qh_dump(const char *label, ehci_qh_t *qh) {
    e_dbg(label); e_dbg(" qhlp="); e_dbg_hex(qh->qhlp);
    e_dbg(" ep_char="); e_dbg_hex(qh->ep_char);
    e_dbg(" overlay.token="); e_dbg_hex(qh->token); e_dbg("\r\n");
}

int ehci_init(usb_hci_t *hc) {
    e_dbg("[EHCI] Init\r\n");
    ehci_priv_t *ep = (ehci_priv_t*)hc->priv;
    ep->mmio_cap = hc->mmio_virt;
    e_dbg("[EHCI] S1\r\n");
    ep->cap_len = *(volatile u8*)ep->mmio_cap;
    e_dbg("[EHCI] S2 cap_len="); e_dbg_hex(ep->cap_len); e_dbg("\r\n");
    ep->mmio_op = hc->mmio_virt + ep->cap_len;
    ep->hcsparams = ehci_cap_readl(ep, EHCI_HCSPARAMS);
    e_dbg("[EHCI] S3 hcsparams="); e_dbg_hex(ep->hcsparams); e_dbg("\r\n");
    ep->hccparams = ehci_cap_readl(ep, EHCI_HCCPARAMS);
    ep->num_ports = EHCI_HCSP_NPORTS(ep->hcsparams);
    ep->is_64bit = EHCI_HCCP_64BIT(ep->hccparams) ? true : false;
    ep->async_qh = NULL;
    ep->async_qh_phys = 0;

    e_dbg("[EHCI] cap_len="); e_dbg_hex(ep->cap_len);
    e_dbg(" ports="); e_dbg_hex(ep->num_ports);
    e_dbg(" 64bit="); e_dbg_hex(ep->is_64bit); e_dbg("\r\n");

    
    e_dbg("[EHCI] S4\r\n");
    ehci_writel(ep, EHCI_USBCMD, EHCI_CMD_HCRESET);
    while (ehci_readl(ep, EHCI_USBCMD) & EHCI_CMD_HCRESET) {
        ehci_delay();
    }
    e_dbg("[EHCI] S5\r\n");

    
    int tmo = 100000;
    while (!(ehci_readl(ep, EHCI_USBSTS) & EHCI_STS_HCH)) {
        if (--tmo <= 0) { e_dbg("[EHCI] Halt timeout\r\n"); return -1; }
        ehci_delay();
    }
    e_dbg("[EHCI] S6\r\n");

    
    if (ep->is_64bit)
        ehci_writel(ep, EHCI_CTRLDSSEG, 0);

    
    
    void *fl_virt;
    u32 fl_phys = (u32)ehci_alloc_dma(&fl_virt);
    if (!fl_phys) { e_dbg("[EHCI] No mem for frame list\r\n"); return -1; }
    {
        u32 *fl = (u32*)fl_virt;
        for (int i = 0; i < 1024; i++) fl[i] = EHCI_LINK_TERM;
    }
    usb_wmb();
    ehci_writel(ep, EHCI_PERIODICLIST, fl_phys);

    
    ehci_writel(ep, EHCI_ASYNCLISTADDR, 0);

    
    void *dummy_virt;
    u32 dummy_phys = (u32)ehci_alloc_dma(&dummy_virt);
    if (!dummy_phys) { e_dbg("[EHCI] No mem for dummy QH\r\n"); return -1; }
    ep->async_qh = (ehci_qh_t*)dummy_virt;
    ep->async_qh_phys = dummy_phys;

    
    ep->async_qh->qhlp = dummy_phys | EHCI_LINK_QH;
    
    ep->async_qh->ep_char = EHCI_QH1_DTC;
    ep->async_qh->ep_cap = EHCI_QH2_MAX_PKT(64);
    ep->async_qh->current_qtd = EHCI_LINK_TERM;
    
    ep->async_qh->next_qtd = EHCI_LINK_TERM;
    ep->async_qh->alt_next_qtd = EHCI_LINK_TERM;
    ep->async_qh->token = 0;
    usb_wmb();

    
    ehci_writel(ep, EHCI_ASYNCLISTADDR, dummy_phys);
    usb_wmb();

    
    ehci_writel(ep, EHCI_USBCMD, EHCI_CMD_RUN | EHCI_CMD_ASYNC_EN | EHCI_CMD_THRESH(2));
    for (volatile int i = 0; i < 100000; i++);

    
    ehci_writel(ep, EHCI_CONFIGFLAG, 1);
    for (volatile int i = 0; i < 100000; i++);

    
    {
        u32 st = ehci_readl(ep, EHCI_USBSTS);
        u32 fr = ehci_readl(ep, EHCI_FRINDEX);
        e_dbg("[EHCI] Ready STS="); e_dbg_hex(st);
        e_dbg(" ASS="); e_dbg_hex((st >> 15) & 1);
        e_dbg(" FR="); e_dbg_hex(fr); e_dbg("\r\n");
        
        for (volatile int i=0;i<10000000;i++);
        fr = ehci_readl(ep, EHCI_FRINDEX);
        e_dbg("[EHCI] After delay FR="); e_dbg_hex(fr); e_dbg("\r\n");
    }
    return 0;
}

static void ehci_check_restart(ehci_priv_t *ep) {
    u32 sts = ehci_readl(ep, EHCI_USBSTS);
    u32 cmd = ehci_readl(ep, EHCI_USBCMD);
    if (sts & EHCI_STS_HCH) {
        e_dbg("[EHCI] Halted! CMD="); e_dbg_hex(cmd); e_dbg(" STS="); e_dbg_hex(sts); e_dbg("\r\n");
        cmd |= EHCI_CMD_RUN | EHCI_CMD_ASYNC_EN | EHCI_CMD_PERIODIC_EN;
        ehci_writel(ep, EHCI_USBCMD, cmd);
        for (volatile int i = 0; i < 10000; i++);
        sts = ehci_readl(ep, EHCI_USBSTS);
        if (!(sts & EHCI_STS_HCH))
            e_dbg("[EHCI] Restarted OK\r\n");
        else
            e_dbg("[EHCI] Restart FAILED\r\n");
    }
}

bool ehci_port_use_companion(usb_hci_t *hc, int port) {
    ehci_priv_t *ep = (ehci_priv_t*)hc->priv;
    if (port < 0 || port >= ep->num_ports) return false;
    return (ehci_readl(ep, EHCI_PORTSC(port)) & EHCI_PORTSC_OWNER) != 0;
}

int ehci_reset_port(usb_hci_t *hc, int port) {
    ehci_priv_t *ep = (ehci_priv_t*)hc->priv;
    if (port < 0 || port >= ep->num_ports) return -1;

    u32 portsc = ehci_readl(ep, EHCI_PORTSC(port));
    e_dbg("[EHCI] Port "); e_dbg_hex(port); e_dbg(" initial PORTSC="); e_dbg_hex(portsc); e_dbg("\r\n");

    if (!(portsc & EHCI_PORTSC_CCS)) {
        e_dbg("[EHCI] Port not connected\r\n");
        return -1;
    }

    if (ehci_port_use_companion(hc, port)) {
        e_dbg("[EHCI] Port owned by companion\r\n");
        return 0;
    }

    if (EHCI_HCSP_PPC(ep->hcsparams) && !(portsc & EHCI_PORTSC_PP)) {
        portsc = ehci_readl(ep, EHCI_PORTSC(port));
        ehci_writel(ep, EHCI_PORTSC(port), portsc | EHCI_PORTSC_PP);
        for (volatile int i = 0; i < 100000; i++);
    }

    ehci_check_restart(ep);

    portsc = ehci_readl(ep, EHCI_PORTSC(port));
    portsc &= ~EHCI_PORTSC_PE;
    ehci_writel(ep, EHCI_PORTSC(port), portsc | EHCI_PORTSC_RESET);

    int tmo = 500000;
    while ((ehci_readl(ep, EHCI_PORTSC(port)) & EHCI_PORTSC_RESET) && --tmo > 0)
        ehci_delay();

    portsc = ehci_readl(ep, EHCI_PORTSC(port));
    portsc &= ~EHCI_PORTSC_RESET;
    portsc |= EHCI_PORTSC_CSC | EHCI_PORTSC_PEC | EHCI_PORTSC_OCC;
    ehci_writel(ep, EHCI_PORTSC(port), portsc);
    for (volatile int i = 0; i < 1000000; i++);

    portsc = ehci_readl(ep, EHCI_PORTSC(port));
    if (!(portsc & EHCI_PORTSC_CCS))
        return -1;

    portsc |= EHCI_PORTSC_PE;
    ehci_writel(ep, EHCI_PORTSC(port), portsc);
    for (volatile int i = 0; i < 100000; i++);

    ehci_check_restart(ep);

    e_dbg("[EHCI] Port "); e_dbg_hex(port); e_dbg(" after reset PORTSC=");
    e_dbg_hex(ehci_readl(ep, EHCI_PORTSC(port))); e_dbg("\r\n");

    return 0;
}

int ehci_port_speed(usb_hci_t *hc, int port) {
    ehci_priv_t *ep = (ehci_priv_t*)hc->priv;
    if (port < 0 || port >= ep->num_ports) return USB_SPEED_FULL;
    u32 portsc = ehci_readl(ep, EHCI_PORTSC(port));
    if (!(portsc & EHCI_PORTSC_CCS)) return USB_SPEED_FULL;
    u32 ls = (portsc >> 10) & 3;
    
    if (ls == 0) return USB_SPEED_HIGH;
    if (ls == 1) return USB_SPEED_LOW;
    return USB_SPEED_FULL;
}

static void* ehci_page_alloc(u32 *phys_out) {
    void *virt;
    u32 phys = (u32)ehci_alloc_dma(&virt);
    if (!phys) return NULL;
    kmemset(virt, 0, 4096);
    *phys_out = phys;
    return virt;
}

int ehci_control_transfer(usb_device_t *dev, usb_setup_packet_t *setup, void *data, int len) {
    ehci_priv_t *ep = (ehci_priv_t*)dev->hc->priv;

    
    
    

    
    u32 page_phys;
    void *page_virt = ehci_page_alloc(&page_phys);
    if (!page_virt) return -1;

    ehci_qh_t *qh = (ehci_qh_t*)page_virt;
    ehci_qtd_t *setup_qtd = (ehci_qtd_t*)((u8*)page_virt + 64);
    ehci_qtd_t *status_qtd = (ehci_qtd_t*)((u8*)page_virt + 128);
    ehci_qtd_t *data_qtd = NULL;
    if (len > 0)
        data_qtd = (ehci_qtd_t*)((u8*)page_virt + 192);

    u32 setup_qtd_phys = page_phys + 64;
    u32 status_qtd_phys = page_phys + 128;
    u32 data_qtd_phys = len > 0 ? page_phys + 192 : 0;

    
    u32 setup_buf_phys;
    void *setup_buf_virt = ehci_page_alloc(&setup_buf_phys);
    if (!setup_buf_virt) { ehci_free_dma(page_phys); return -1; }
    kmemcpy(setup_buf_virt, setup, sizeof(usb_setup_packet_t));

    u32 data_buf_phys = 0;
    void *data_buf_virt = NULL;
    if (len > 0) {
        data_buf_phys = (u32)ehci_alloc_dma(&data_buf_virt);
        if (!data_buf_phys) { ehci_free_dma(page_phys); ehci_free_dma(setup_buf_phys); return -1; }
        if (!(setup->bmRequestType & USB_DIR_IN))
            kmemcpy(data_buf_virt, data, len);
        else
            kmemset(data_buf_virt, 0, len);
    }

    u8 status_pid = (setup->bmRequestType & USB_DIR_IN) ? EHCI_PID_OUT : EHCI_PID_IN;
    u8 data_pid = (setup->bmRequestType & USB_DIR_IN) ? EHCI_PID_IN : EHCI_PID_OUT;

    
    kmemset(setup_qtd, 0, sizeof(ehci_qtd_t));
    setup_qtd->next_qtd = data_qtd ? data_qtd_phys : status_qtd_phys;
    setup_qtd->alt_next_qtd = EHCI_LINK_TERM;
    setup_qtd->token = EHCI_QTD_ACTIVE | EHCI_QTD_CERR(3) | EHCI_QTD_PID(EHCI_PID_SETUP)
                        | ((sizeof(usb_setup_packet_t) << 16) & 0x7FFF0000);
    setup_qtd->buf[0] = setup_buf_phys;

    
    if (data_qtd) {
        kmemset(data_qtd, 0, sizeof(ehci_qtd_t));
        data_qtd->next_qtd = status_qtd_phys;
        data_qtd->alt_next_qtd = EHCI_LINK_TERM;
        data_qtd->token = EHCI_QTD_ACTIVE | EHCI_QTD_CERR(3) | EHCI_QTD_PID(data_pid)
                            | ((len << 16) & 0x7FFF0000) | EHCI_QTD_TOGGLE;
        data_qtd->buf[0] = data_buf_phys;
    }

    
    kmemset(status_qtd, 0, sizeof(ehci_qtd_t));
    status_qtd->next_qtd = EHCI_LINK_TERM;
    status_qtd->alt_next_qtd = EHCI_LINK_TERM;
    status_qtd->token = EHCI_QTD_ACTIVE | EHCI_QTD_CERR(3) | EHCI_QTD_PID(status_pid)
                        | EHCI_QTD_TOGGLE;

    
    kmemset(qh, 0, sizeof(ehci_qh_t));
    u32 ep_char = EHCI_QH1_DEV_ADDR(dev->address) | EHCI_QH1_EP_NUM(0) | EHCI_QH1_DTC;
    if (dev->speed == USB_SPEED_HIGH)
        ep_char |= EHCI_QH1_EPS(2);
    else if (dev->speed == USB_SPEED_LOW)
        ep_char |= EHCI_QH1_EPS(1);
    else
        ep_char |= EHCI_QH1_EPS(0); 

    u16 mps = dev->max_packet0 ? dev->max_packet0 : 8;
    if (mps > 64) mps = 64;

    qh->ep_char = ep_char;
    qh->ep_cap = EHCI_QH2_MAX_PKT(mps) | EHCI_QH2_C_MULT(0) | EHCI_QH2_NAK_RL(15);
    qh->current_qtd = EHCI_LINK_TERM;
    qh->next_qtd = setup_qtd_phys;
    qh->alt_next_qtd = EHCI_LINK_TERM;
    qh->token = setup_qtd->token;
    qh->buf[0] = setup_buf_phys;

    usb_wmb();

    u32 old_next = ep->async_qh->qhlp;
    ep->async_qh->qhlp = page_phys | EHCI_LINK_QH;
    qh->qhlp = old_next;
    usb_wmb();

    u32 cmd = ehci_readl(ep, EHCI_USBCMD);
    ehci_writel(ep, EHCI_USBCMD, cmd | EHCI_CMD_ASYNC_EN | EHCI_CMD_IAAD);
    usb_wmb();

    
    int timedout = 0;
    volatile u32 *status_token = &status_qtd->token;
    volatile u32 *setup_token = &setup_qtd->token;
    int tmo = 5000000;
    while (*status_token & EHCI_QTD_ACTIVE) {
        if ((tmo & 0xFFFFF) == 0) {
            e_dbg("[EHCI] poll SETUP="); e_dbg_hex(*setup_token);
            e_dbg(" STATUS="); e_dbg_hex(*status_token);
            e_dbg(" FR="); e_dbg_hex(ehci_readl(ep, EHCI_FRINDEX));
            e_dbg(" ASS="); e_dbg_hex((ehci_readl(ep, EHCI_USBSTS) >> 15) & 1);
            e_dbg("\r\n");
        }
        if (--tmo == 0) {
            e_dbg("[EHCI] CTL timeout  SETUP="); e_dbg_hex(*setup_token);
            e_dbg(" STATUS="); e_dbg_hex(*status_token);
            e_dbg(" ST="); e_dbg_hex(ehci_readl(ep, EHCI_USBSTS));
            e_dbg(" CMD="); e_dbg_hex(ehci_readl(ep, EHCI_USBCMD));
            e_dbg("\r\n");
            timedout = 1;
            goto cleanup;
        }
        for (volatile int i = 0; i < 10; i++);
    }

    
    if (len > 0 && data && (setup->bmRequestType & USB_DIR_IN))
        kmemcpy(data, data_buf_virt, len);

    
    if (setup_qtd->token & (EHCI_QTD_HALTED | EHCI_QTD_BABBLE | EHCI_QTD_DATA_BUFERR)) {
        e_dbg("[EHCI] CTL error SETUP="); e_dbg_hex(setup_qtd->token);
        e_dbg(" STATUS="); e_dbg_hex(status_qtd->token); e_dbg("\r\n");
        timedout = 1;
    }

cleanup:
    ep->async_qh->qhlp = qh->qhlp;
    usb_wmb();

    ehci_free_dma(setup_buf_phys);
    if (data_buf_phys) ehci_free_dma(data_buf_phys);
    ehci_free_dma(page_phys); 
    return timedout ? -1 : 0;
}

int ehci_bulk_transfer(usb_device_t *dev, int ep, void *data, int len, int toggle) {
    ehci_priv_t *epriv = (ehci_priv_t*)dev->hc->priv;
    u8 pid = (ep & 0x80) ? EHCI_PID_IN : EHCI_PID_OUT;
    u8 ep_num = ep & 0x0F;
    int max_pkt = (ep & 0x80) ? dev->ep_in.wMaxPacketSize : dev->ep_out.wMaxPacketSize;
    if (max_pkt == 0) max_pkt = 64;
    int hw_toggle = toggle;

    int transferred = 0;
    u8 *ptr = (u8*)data;

    while (transferred < len) {
        int chunk = len - transferred;
        if (chunk > max_pkt * 20) chunk = max_pkt * 20;

        
        u32 page_phys;
        void *page_virt = ehci_page_alloc(&page_phys);
        if (!page_virt) return transferred ? transferred : -1;

        ehci_qh_t *qh = (ehci_qh_t*)page_virt;
        ehci_qtd_t *qtd = (ehci_qtd_t*)((u8*)page_virt + 64);

        u32 qtd_phys = page_phys + 64;

        
        u32 buf_phys;
        void *buf_virt;
        {
            u64 bp = ehci_alloc_dma(&buf_virt);
            if (!bp) { ehci_free_dma(page_phys); return transferred ? transferred : -1; }
            buf_phys = (u32)bp;
        }

        if (pid == EHCI_PID_OUT)
            kmemcpy(buf_virt, ptr + transferred, chunk);
        else
            kmemset(buf_virt, 0, chunk);

        
        kmemset(qtd, 0, sizeof(ehci_qtd_t));
        qtd->next_qtd = EHCI_LINK_TERM;
        qtd->alt_next_qtd = EHCI_LINK_TERM;
        qtd->token = EHCI_QTD_ACTIVE | EHCI_QTD_CERR(3) | EHCI_QTD_PID(pid)
                      | ((chunk << 16) & 0x7FFF0000)
                      | (hw_toggle ? EHCI_QTD_TOGGLE : 0);
        qtd->buf[0] = buf_phys;

        
        kmemset(qh, 0, sizeof(ehci_qh_t));
        u32 ec = EHCI_QH1_DEV_ADDR(dev->address) | EHCI_QH1_EP_NUM(ep_num) | EHCI_QH1_DTC;
        if (dev->speed == USB_SPEED_HIGH) ec |= EHCI_QH1_EPS(2);
        else if (dev->speed == USB_SPEED_LOW) ec |= EHCI_QH1_EPS(1);
        qh->ep_char = ec;
        qh->ep_cap = EHCI_QH2_MAX_PKT(max_pkt) | EHCI_QH2_C_MULT(0);
        qh->current_qtd = EHCI_LINK_TERM;
        qh->next_qtd = qtd_phys;
        qh->alt_next_qtd = EHCI_LINK_TERM;
        qh->token = 0;
        usb_wmb();

        
        u32 old_next = epriv->async_qh->qhlp;
        epriv->async_qh->qhlp = page_phys | EHCI_LINK_QH;
        qh->qhlp = old_next;
        usb_wmb();

        u32 cmd = ehci_readl(epriv, EHCI_USBCMD);
        ehci_writel(epriv, EHCI_USBCMD, cmd | EHCI_CMD_ASYNC_EN | EHCI_CMD_IAAD);
        usb_wmb();

        
        volatile u32 *vtoken = &qtd->token;
        int tmo = 5000000;
        while (*vtoken & EHCI_QTD_ACTIVE) {
            if (--tmo == 0) {
                e_dbg("[EHCI] Bulk timeout!\r\n");
                goto bulk_err;
            }
            for (volatile int i = 0; i < 10; i++);
        }

        if (*vtoken & (EHCI_QTD_HALTED | EHCI_QTD_BABBLE)) {
            e_dbg("[EHCI] Bulk error tok="); e_dbg_hex(*vtoken); e_dbg("\r\n");
            goto bulk_err;
        }

        
        if (pid == EHCI_PID_IN && chunk > 0)
            kmemcpy(ptr + transferred, buf_virt, chunk);

        
        epriv->async_qh->qhlp = qh->qhlp;
        usb_wmb();
        ehci_free_dma(buf_phys);
        ehci_free_dma(page_phys);

        transferred += chunk;
        hw_toggle ^= 1;
        if (chunk < max_pkt) break;
        continue;

bulk_err:
        epriv->async_qh->qhlp = qh->qhlp;
        usb_wmb();
        ehci_free_dma(buf_phys);
        ehci_free_dma(page_phys);
        return transferred ? transferred : -1;
    }

    if (transferred > 0) {
        if (ep & 0x80)
            dev->bulk_in_toggle = hw_toggle;
        else
            dev->bulk_out_toggle = hw_toggle;
    }

    return transferred;
}

#define EHCI_MMIO_VADDR 0xFFFF810000000000ULL
static void ehci_map_mmio(u64 phys) {
    u64 cr3 = paging_get_cr3();
    
    
    
    for (int i = 0; i < 16; i++) {
        u64 vaddr = EHCI_MMIO_VADDR + i * 0x1000;
        u64 paddr = phys + i * 0x1000;
        paging_map_page(cr3, vaddr, paddr, PAGE_PRESENT | PAGE_WRITE | (1ULL << 4));
    }
}

int ehci_probe(usb_hci_t *hc, pci_device_t *pci) {
    if (pci->class_code != 0x0C || pci->subclass != 0x03 || pci->prog_if != 0x20)
        return -1;

    e_dbg("[EHCI] Found at PCI "); e_dbg_hex(pci->bus);
    e_dbg(":"); e_dbg_hex(pci->dev); e_dbg("."); e_dbg_hex(pci->func);
    e_dbg(" BAR0="); e_dbg_hex(pci->bar[0]); e_dbg("\r\n");

    u32 bar0 = pci->bar[0];
    if (bar0 & 1) {
        e_dbg("[EHCI] BAR0 is I/O, skipping\r\n");
        return -1;
    }

    hc->type = HCI_EHCI;
    hc->mmio_base = bar0 & ~0x0F;
    hc->num_ports = 0;
    hc->bus = pci->bus;
    hc->dev = pci->dev;
    hc->func = pci->func;
    hc->irq = pci->irq_line;

    
    u32 cmd = pci_read_config(pci->bus, pci->dev, pci->func, PCI_REG_COMMAND);
    cmd |= 2 | 4;
    pci_write_config(pci->bus, pci->dev, pci->func, PCI_REG_COMMAND, cmd);

    
    ehci_map_mmio(hc->mmio_base);
    hc->mmio_virt = (void*)EHCI_MMIO_VADDR;

    e_dbg("[EHCI] MMIO phys=0x"); e_dbg_hex(hc->mmio_base);
    e_dbg(" virt=0x"); e_dbg_hex((u64)hc->mmio_virt); e_dbg("\r\n");

    ehci_priv_t *ep = (ehci_priv_t*)kmalloc(sizeof(ehci_priv_t));
    if (!ep) return -1;
    kmemset(ep, 0, sizeof(ehci_priv_t));
    hc->priv = ep;

    int ret = ehci_init(hc);
    if (ret == 0) {
        ehci_priv_t *ep2 = (ehci_priv_t*)hc->priv;
        hc->num_ports = ep2->num_ports;
    }
    return ret;
}
