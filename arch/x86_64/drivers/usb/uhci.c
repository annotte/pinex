#include "uhci.h"
#include "../../include/io.h"
#include <mm.h>
#include <paging.h>
#include <vga.h>
#include <string.h>

#ifndef USB_DEBUG
#define usb_dbg(...) ((void)0)
#define usb_dbg_hex(v) ((void)0)
#else
static void usb_dbg(const char *s) {
    while (*s) {
        int t = 100000;
        while (!(inb(0x3F8 + 5) & 0x20) && --t);
        if (t > 0) outb(0x3F8, *s);
        s++;
    }
}
static void usb_dbg_hex(u64 v) {
    char buf[19]; buf[0]='0'; buf[1]='x';
    for (int i=15;i>=2;i--){u8 n=v&0xF;buf[i]=n<10?'0'+n:'a'+n-10;v>>=4;}
    buf[18]=0; usb_dbg(buf);
}
#endif

#define UHCI_IO_DELAY 5

static inline u16 uhci_readw(usb_hci_t *hc, u16 reg) { return inw(hc->io_base + reg); }
static inline void uhci_writew(usb_hci_t *hc, u16 reg, u16 val) { outw(hc->io_base + reg, val); }
static inline u32 uhci_readl(usb_hci_t *hc, u16 reg) { return inl(hc->io_base + reg); }
static inline void uhci_writel(usb_hci_t *hc, u16 reg, u32 val) { outl(hc->io_base + reg, val); }
static inline u8 uhci_readb(usb_hci_t *hc, u16 reg) { return inb(hc->io_base + reg); }
static inline void uhci_writeb(usb_hci_t *hc, u16 reg, u8 val) { outb(hc->io_base + reg, val); }

static void uhci_delay(void) { for (volatile int i=0;i<UHCI_IO_DELAY;i++); }

int uhci_init(usb_hci_t *hc) {
    uhci_priv_t *up = (uhci_priv_t*)hc->priv;
    usb_dbg("[UHCI] Init IO=0x"); usb_dbg_hex(hc->io_base); usb_dbg("\r\n");

    
    u32 cmd = pci_read_config(hc->bus, hc->dev, hc->func, PCI_REG_COMMAND);
    cmd |= 4; cmd |= 1;
    pci_write_config(hc->bus, hc->dev, hc->func, PCI_REG_COMMAND, cmd);

    uhci_writew(hc, UHCI_USBCMD, UHCI_CMD_HCRESET);
    uhci_delay();
    int timeout = 1000;
    while (uhci_readw(hc, UHCI_USBCMD) & UHCI_CMD_HCRESET) {
        if (--timeout == 0) return -1; uhci_delay();
    }

    u32 fl_phys = (u32)phys_alloc_page();
    if (!fl_phys) return -1;
    up->frame_list_phys = (u32*)fl_phys;
    up->frame_list_virt = PHYS_TO_VIRT(fl_phys);
    kmemset(up->frame_list_virt, 0, 4096);

    u64 qh_phys = phys_alloc_page();
    if (!qh_phys) { phys_free_page(fl_phys); return -1; }
    uhci_qh_t *qh = (uhci_qh_t*)PHYS_TO_VIRT(qh_phys);
    kmemset(qh, 0, sizeof(uhci_qh_t));
    qh->link = UHCI_LINK_TERM;
    qh->element = UHCI_LINK_TERM;
    up->bulk_qh = qh;

    u32 qh_link = (u32)qh_phys | UHCI_LINK_QH;
    u32 *fl = (u32*)up->frame_list_virt;
    for (int i=0;i<UHCI_NUM_FRAMES;i++) fl[i]=qh_link;

    uhci_writel(hc, UHCI_FLBASEADD, fl_phys);
    uhci_writeb(hc, UHCI_SOFMOD, 64);
    uhci_writew(hc, UHCI_USBCMD, UHCI_CMD_MAXP);
    uhci_writew(hc, UHCI_USBCMD, UHCI_CMD_MAXP | UHCI_CMD_CF);
    uhci_writew(hc, UHCI_USBSTS, 0x003F);
    uhci_writew(hc, UHCI_USBCMD, UHCI_CMD_MAXP | UHCI_CMD_CF | UHCI_CMD_RUN);
    for (volatile int i=0;i<10000;i++);

    if (uhci_readw(hc, UHCI_USBSTS) & UHCI_STS_HCH) return -1;
    usb_dbg("[UHCI] Ready\r\n");
    return 0;
}

static int uhci_submit_td(usb_hci_t *hc, u8 pid, u8 dev_addr, u8 ep, int toggle, u8 *data, int len) {
    if (len > 4096) return -1;
    uhci_priv_t *up = (uhci_priv_t*)hc->priv;
    u64 td_phys = phys_alloc_page();
    if (!td_phys) return -1;
    uhci_td_t *td = (uhci_td_t*)PHYS_TO_VIRT(td_phys);
    kmemset(td,0,sizeof(uhci_td_t));

    u64 buf_phys=0; void *buf_virt=NULL;
    if (data && len>0) {
        buf_phys=phys_alloc_page();
        if(!buf_phys){phys_free_page(td_phys);return -1;}
        buf_virt=PHYS_TO_VIRT(buf_phys);
        if(pid==USB_PID_OUT||pid==USB_PID_SETUP) kmemcpy(buf_virt,data,len);
        else kmemset(buf_virt,0,len);
    }

    u32 token=(pid&0xFF);
    token|=(dev_addr&0x7F)<<8;
    token|=(ep&0x0F)<<15;
    if(toggle) token|=(1<<19);
    if(len>0&&len<=1024) token|=((len-1)&0x7FF)<<21;

    td->link=UHCI_LINK_TERM;
    td->status=UHCI_TD_ACTIVE;
    td->token=token;
    td->buffer=(u32)buf_phys;

    up->bulk_qh->element=(u32)td_phys;
    usb_wmb();

    volatile u32 *td_status=&td->status;
    int tmo=2000000;
    while(*td_status&UHCI_TD_ACTIVE){
        if((tmo&0xFFFF)==0) uhci_writew(hc,UHCI_USBSTS,0x003F);
        if((tmo&0x7FFF)==0) (void)uhci_readw(hc,UHCI_USBSTS);
        if(--tmo==0){
            usb_dbg("[UHCI] TD timeout! status=");usb_dbg_hex(*td_status);usb_dbg(" token=");usb_dbg_hex(td->token);usb_dbg("\r\n");
            uhci_writew(hc,UHCI_USBSTS,0x003F);
            up->bulk_qh->element=UHCI_LINK_TERM;
            if(buf_phys) phys_free_page(buf_phys);
            phys_free_page(td_phys);
            return -1;
        }
    }

    if(*td_status&(UHCI_TD_STALLED|UHCI_TD_BUFERR|UHCI_TD_BABBLE)){
        usb_dbg("[UHCI] TD error: status=");usb_dbg_hex(*td_status);usb_dbg("\r\n");
        uhci_writew(hc,UHCI_USBSTS,0x003F);
        up->bulk_qh->element=UHCI_LINK_TERM;
        if(buf_phys) phys_free_page(buf_phys);
        phys_free_page(td_phys);
        return -1;
    }

    if((pid==USB_PID_IN)&&data&&len>0&&buf_virt){
        u32 actlen=(td->token>>21)&0x7FF;
        usb_dbg("[UHCI] IN dev=");usb_dbg_hex(dev_addr);
        usb_dbg(" act=");usb_dbg_hex(actlen);
        usb_dbg(" req=");usb_dbg_hex(len);
        usb_dbg(" first=");usb_dbg_hex(*(u32*)buf_virt);
        usb_dbg("\r\n");
        kmemcpy(data,buf_virt,len);
    }

    up->bulk_qh->element=UHCI_LINK_TERM;
    if(buf_phys) phys_free_page(buf_phys);
    phys_free_page(td_phys);
    return 0;
}

int uhci_control_transfer(usb_device_t *dev, usb_setup_packet_t *setup, void *data, int len) {
    int ret = uhci_submit_td(dev->hc, USB_PID_SETUP, dev->address, 0, 0, (u8*)setup, sizeof(usb_setup_packet_t));
    if(ret<0) return -1;
    if(len>0){
        u8 pid=(setup->bmRequestType&USB_DIR_IN)?USB_PID_IN:USB_PID_OUT;
        ret=uhci_submit_td(dev->hc,pid,dev->address,0,1,(u8*)data,len);
        if(ret<0) return -1;
    }
    u8 status_pid=(setup->bmRequestType&USB_DIR_IN)?USB_PID_OUT:USB_PID_IN;
    ret=uhci_submit_td(dev->hc,status_pid,dev->address,0,1,NULL,0);
    if(ret<0) return -1;
    return 0;
}

int uhci_bulk_transfer(usb_device_t *dev, int ep, void *data, int len, int toggle) {
    u8 pid=(ep&0x80)?USB_PID_IN:USB_PID_OUT;
    u8 ep_num=ep&0x0F;
    int transferred=0;
    u8 *ptr=(u8*)data;
    int max_pkt=(ep&0x80)?dev->ep_in.wMaxPacketSize:dev->ep_out.wMaxPacketSize;
    if(max_pkt==0) max_pkt=64;
    int pkt_toggle=toggle;
    while(transferred<len){
        int chunk=len-transferred;
        if(chunk>max_pkt) chunk=max_pkt;
        int ret=uhci_submit_td(dev->hc,pid,dev->address,ep_num,pkt_toggle,ptr+transferred,chunk);
        if(ret<0) return transferred ? transferred : -1;
        transferred+=chunk;
        pkt_toggle^=1;
        if(chunk<max_pkt) break;
    }
    if (transferred > 0) {
        if (ep & 0x80)
            dev->bulk_in_toggle = pkt_toggle;
        else
            dev->bulk_out_toggle = pkt_toggle;
    }
    return transferred;
}

int uhci_reset_port(usb_hci_t *hc, int port) {
    u16 reg=(port==0)?UHCI_PORTSC1:UHCI_PORTSC2;
    u16 portsc=uhci_readw(hc,reg);
    if(!(portsc&UHCI_PORTSC_CCS)) return -1;
    uhci_writew(hc,reg,UHCI_PORTSC_RESET);
    for(volatile int i=0;i<5000000;i++);
    uhci_writew(hc,reg,0);
    for(volatile int i=0;i<100000;i++);
    portsc=uhci_readw(hc,reg);
    uhci_writew(hc,reg,portsc|UHCI_PORTSC_PE);
    for(volatile int i=0;i<100000;i++);
    return 0;
}

static u16 uhci_find_io_base(pci_device_t *pci) {
    for (int i = 0; i < 6; i++) {
        u32 bar = pci->bar[i];
        if (bar & 1)
            return (u16)(bar & ~0x03);
    }
    return 0;
}

int uhci_probe(usb_hci_t *hc, pci_device_t *pci) {
    if(pci->class_code!=0x0C||pci->subclass!=0x03||pci->prog_if!=0x00)
        return -1;
    u16 io = uhci_find_io_base(pci);
    if (!io) return -1;
    usb_dbg("[UHCI] Found at IO=0x");usb_dbg_hex(io);usb_dbg("\r\n");
    hc->type=HCI_UHCI;
    hc->num_ports=2;
    hc->io_base=io;
    hc->bus=pci->bus;hc->dev=pci->dev;hc->func=pci->func;hc->irq=pci->irq_line;

    uhci_priv_t *up=(uhci_priv_t*)kmalloc(sizeof(uhci_priv_t));
    if(!up) return -1;
    kmemset(up,0,sizeof(uhci_priv_t));
    hc->priv=up;
    return uhci_init(hc);
}
