#include "usb_hci.h"
#include "xhci.h"
#include "../../include/io.h"
#include <mm.h>
#include <paging.h>
#include <vga.h>
#include <string.h>

#ifndef USB_DEBUG
#define x_dbg(...) ((void)0)
#define x_dbg_hex(v) ((void)0)
#else
static void x_dbg(const char *s) {
    while (*s) {
        int t = 100000;
        while (!(inb(0x3F8 + 5) & 0x20) && --t);
        if (t > 0) outb(0x3F8, *s);
        s++;
    }
}
static void x_dbg_hex(u64 v) {
    char buf[19]; buf[0]='0'; buf[1]='x';
    for (int i=15;i>=2;i--){u8 n=v&0xF;buf[i]=n<10?'0'+n:'a'+n-10;v>>=4;}
    buf[18]=0; x_dbg(buf);
}
#endif

static inline u32 xhci_readl(void *base, u32 reg) {
    return *(volatile u32*)(base + reg);
}
static inline void xhci_writel(void *base, u32 reg, u32 val) {
    *(volatile u32*)(base + reg) = val;
}
static inline u64 xhci_readq(void *base, u32 reg) {
    return *(volatile u64*)(base + reg);
}
static inline void xhci_writeq(void *base, u32 reg, u64 val) {
    *(volatile u64*)(base + reg) = val;
}

static void xhci_delay(void) { for (volatile int i=0;i<1000;i++); }

static u64 xhci_alloc_dma(void **virt) {
    u64 phys = phys_alloc_page();
    if (!phys) return 0;
    *virt = PHYS_TO_VIRT(phys);
    kmemset(*virt, 0, 4096);
    return phys;
}
static void xhci_free_dma(u64 phys) { if (phys) phys_free_page(phys); }

#define XHCI_MMIO_VADDR 0xFFFF820000000000ULL
#define XHCI_MMIO_PAGES 64u

/* Map the controller BAR only after validating the PCI resource.  The old
 * implementation silently ignored mapping failures and immediately touched
 * XHCI_MMIO_VADDR, turning a missing/invalid BAR into an unrecoverable #PF. */
static int xhci_map_mmio(u64 phys_page) {
    if (!phys_page || (phys_page & 0xFFFu))
        return -1;

    u64 cr3 = paging_get_cr3();
    if (!cr3)
        return -1;

    for (u32 i = 0; i < XHCI_MMIO_PAGES; i++) {
        u64 vaddr = XHCI_MMIO_VADDR + (u64)i * 0x1000u;
        u64 paddr = phys_page + (u64)i * 0x1000u;
        paging_map_page(cr3, vaddr, paddr,
                        PAGE_PRESENT | PAGE_WRITE | (1ULL << 4)); /* PCD */
        if (paging_virt_to_phys(cr3, vaddr) != paddr) {
            for (u32 j = 0; j <= i; j++)
                (void)paging_unmap_page(cr3, XHCI_MMIO_VADDR + (u64)j * 0x1000u);
            return -1;
        }
    }
    return 0;
}

#define XHCI_RING_SIZE 16

static void xhci_ring_init(xhci_trb_t *ring, u64 ring_phys) {
    kmemset(ring, 0, XHCI_RING_SIZE * sizeof(xhci_trb_t));
    ring[XHCI_RING_SIZE - 1].params[0] = (u32)(ring_phys & 0xFFFFFFFF);
    ring[XHCI_RING_SIZE - 1].params[1] = (u32)(ring_phys >> 32);
    ring[XHCI_RING_SIZE - 1].status = 0;
    ring[XHCI_RING_SIZE - 1].control = XHCI_TRB_TYPE(XHCI_TRB_LINK) | XHCI_TRB_TC;
}

static void xhci_ring_push(xhci_trb_t *ring, int *enq, u8 *ccs, xhci_trb_t *trb) {
    if (*enq == XHCI_RING_SIZE - 1) {
        ring[XHCI_RING_SIZE - 1].control = XHCI_TRB_TYPE(XHCI_TRB_LINK) | XHCI_TRB_TC |
                                            (*ccs ? XHCI_TRB_C : 0);
        usb_wmb();
        *enq = 0;
        *ccs ^= 1;
    }
    int idx = *enq;
    trb->control |= (*ccs ? XHCI_TRB_C : 0);
    ring[idx] = *trb;
    usb_wmb();
    *enq = idx + 1;
}

/* consume one event from the event ring; returns 1 if a new event existed */
static int xhci_evt_next(xhci_priv_t *xp, xhci_event_trb_t *out) {
    xhci_event_trb_t *ev = &xp->evt_ring[xp->evt_deq];
    usb_rmb();
    if ((ev->control & XHCI_TRB_C) != (xp->evt_ccs ? XHCI_TRB_C : 0))
        return 0;
    *out = *ev;
    xp->evt_deq = (xp->evt_deq + 1) % xp->evt_ring_size;
    if (xp->evt_deq == 0) xp->evt_ccs ^= 1;
    u64 erdp = xp->evt_ring_phys + xp->evt_deq * sizeof(xhci_event_trb_t);
    xhci_writeq(xp->mmio_rt, XHCI_ERDP, erdp);
    usb_wmb();
    return 1;
}

static int xhci_wait_event(xhci_priv_t *xp, u32 type, u8 slot, u16 dci, u64 want_ptr,
                           u32 *cc_out, u32 *trb_len, int timeout) {
    int tmo = timeout;
    while (tmo--) {
        xhci_event_trb_t ev;
        while (xhci_evt_next(xp, &ev)) {
            u32 etype = XHCI_TRB_TYPE_GET(ev.control);
            u8 eslot = XHCI_TRB_TO_SLOT_ID(ev.control);
            u16 edci = XHCI_TRB_TO_EP_ID(ev.control);
            u32 cc = XHCI_TRB_CC_GET(ev.status);
            if (etype == type && eslot == slot && (dci == 0 || edci == dci) &&
                (want_ptr == 0 || ev.buffer == want_ptr)) {
                if (cc_out) *cc_out = cc;
                if (trb_len) *trb_len = XHCI_TRB_LEN_GET(ev.status);
                return 0;
            }
        }
        xhci_delay();
    }
    return -1;
}

static int xhci_cmd(xhci_priv_t *xp, xhci_trb_t *trb, u8 slot, u32 *cc_out, u8 *slot_out) {
    (void)slot;
    int idx = xp->cmd_enq;
    xhci_ring_push(xp->cmd_ring, &xp->cmd_enq, &xp->cmd_ccs, trb);
    xhci_writel(xp->mmio_doorbell, 0, 0);
    usb_wmb();

    u64 want_ptr = xp->cmd_ring_phys + idx * 16;
    int tmo = 10000000;
    while (tmo--) {
        xhci_event_trb_t ev;
        while (xhci_evt_next(xp, &ev)) {
            u32 etype = XHCI_TRB_TYPE_GET(ev.control);
            u32 cc = XHCI_TRB_CC_GET(ev.status);
            if (etype == XHCI_TRB_CMD_COMP_EV && ev.buffer == want_ptr) {
                if (cc_out) *cc_out = cc;
                if (slot_out) *slot_out = XHCI_TRB_TO_SLOT_ID(ev.control);
                return (cc == XHCI_CC_SUCCESS) ? 0 : -1;
            }
        }
        xhci_delay();
    }
    return -1;
}

static int xhci_enable_slot(xhci_priv_t *xp, u8 *slot_out) {
    xhci_trb_t trb;
    kmemset(&trb, 0, sizeof(trb));
    trb.control = XHCI_TRB_TYPE(XHCI_TRB_ENABLE_SLOT);
    u32 cc = 0;
    if (xhci_cmd(xp, &trb, 0, &cc, slot_out) < 0) {
        x_dbg("[XHCI] EnableSlot failed cc="); x_dbg_hex(cc); x_dbg("\r\n");
        return -1;
    }
    x_dbg("[XHCI] EnableSlot ok slot="); x_dbg_hex(*slot_out); x_dbg("\r\n");
    return 0;
}

static int xhci_address_device(xhci_priv_t *xp, xhci_slot_state_t *st,
                               usb_device_t *dev) {
    int ctx_size = xp->csz ? 64 : 32;
    void *in = st->in_ctx;
    kmemset(in, 0, 4096);

    xhci_input_ctx_t *ictx = (xhci_input_ctx_t*)in;
    ictx->drop_flags = 0;
    ictx->add_flags = XHCI_SLOT_FLAG | XHCI_EP0_FLAG;

    xhci_slot_ctx_t *slot = (xhci_slot_ctx_t*)(in + ctx_size);
    xhci_ep_ctx_t *ep0 = (xhci_ep_ctx_t*)(in + 2 * ctx_size);

    slot->dev_info = XHCI_SLOT_SPEED(st->speed) | XHCI_SLOT_ROUTE(0) | XHCI_SLOT_LAST_CTX(1);
    slot->dev_info2 = XHCI_SLOT_PORT(dev->port + 1);
    slot->tt_info = 0;
    slot->dev_state = 0;

    u32 mps0 = 8;
    if (st->speed == 4) mps0 = 512;       /* SuperSpeed */
    else if (st->speed == 3) mps0 = 64;   /* High-Speed; FS/LS start at 8 */

    ep0->ep_info = XHCI_EP_INTERVAL(0) | XHCI_EP_MULT(0);
    ep0->ep_info2 = XHCI_EP_CERR(3) | XHCI_EP_TYPE(XHCI_EP_TYPE_CTRL) | XHCI_EP_MAX_PKT(mps0);
    ep0->deq = st->ep0_tr_phys | XHCI_EP_DCS;
    ep0->tx_info = XHCI_EP_AVG_TRB_LEN(8);

    usb_wmb();

    xhci_trb_t trb;
    kmemset(&trb, 0, sizeof(trb));
    trb.params[0] = (u32)(st->in_ctx_phys & 0xFFFFFFFF);
    trb.params[1] = (u32)(st->in_ctx_phys >> 32);
    trb.status = 0;
    trb.control = XHCI_TRB_TYPE(XHCI_TRB_ADDRESS_DEV) | XHCI_TRB_SLOT_ID(st->slot_id);

    u32 cc = 0;
    int ret = xhci_cmd(xp, &trb, st->slot_id, &cc, NULL);
    x_dbg("[XHCI] AddrDev cc="); x_dbg_hex(cc); x_dbg("\r\n");
    return ret;
}

static int xhci_setup_slot(xhci_priv_t *xp, usb_device_t *dev) {
    if (dev->hci_slot) return 0;
    for (int i = 0; i < 8; i++) {
        xhci_slot_state_t *st = &xp->slots[i];
        if (st->used) continue;

        u8 slot_id = 0;
        if (xhci_enable_slot(xp, &slot_id) < 0) return -1;
        /* This driver deliberately owns eight software slot contexts. */
        if (slot_id == 0 || slot_id > 8) {
            x_dbg("[XHCI] Controller returned unsupported slot id\r\n");
            return -1;
        }

        st->used = true;
        st->slot_id = slot_id;
        st->ep0_enq = 0; st->ep0_ccs = 1;
        st->int_enq = 0; st->int_ccs = 1;
        st->bulk_in_enq = st->bulk_out_enq = 0;
        st->bulk_in_ccs = st->bulk_out_ccs = 1;
        st->bulk_ep_cfg = false;
        st->int_pending = false;

        u32 portsc = xhci_readl(xp->mmio_op, XHCI_PORTSC(dev->port));
        st->speed = XHCI_PSC_SPEED(portsc);
        x_dbg("[XHCI] Slot "); x_dbg_hex(slot_id); x_dbg(" port="); x_dbg_hex(dev->port);
        x_dbg(" speed="); x_dbg_hex(st->speed); x_dbg("\r\n");

        void *out_v = NULL, *in_v = NULL, *r_v = NULL;
        st->out_ctx_phys = xhci_alloc_dma(&out_v);
        st->in_ctx_phys = xhci_alloc_dma(&in_v);
        st->ep0_tr_phys = xhci_alloc_dma(&r_v);
        if (!st->out_ctx_phys || !st->in_ctx_phys || !st->ep0_tr_phys) return -1;
        st->out_ctx = out_v;
        st->in_ctx = in_v;
        st->ep0_tr = r_v;
        xhci_ring_init(st->ep0_tr, st->ep0_tr_phys);

        xp->dcbaa[slot_id] = st->out_ctx_phys;
        usb_wmb();

        dev->hci_slot = slot_id;

        if (xhci_address_device(xp, st, dev) < 0) {
            x_dbg("[XHCI] Address device failed\r\n");
            return -1;
        }
        return 0;
    }
    return -1;
}

static int xhci_configure_int_ep(xhci_priv_t *xp, xhci_slot_state_t *st,
                                 usb_device_t *dev, u8 ep_num, u8 interval, u16 mps) {
    int ctx_size = xp->csz ? 64 : 32;
    void *in = st->in_ctx;
    kmemset(in, 0, 4096);

    xhci_input_ctx_t *ictx = (xhci_input_ctx_t*)in;
    ictx->drop_flags = 0;
    u8 dci = 2 * ep_num + 1;
    ictx->add_flags = XHCI_SLOT_FLAG | (1 << dci);

    xhci_slot_ctx_t *slot = (xhci_slot_ctx_t*)(in + ctx_size);
    xhci_ep_ctx_t *ep = (xhci_ep_ctx_t*)(in + (dci + 1) * ctx_size);

    slot->dev_info = XHCI_SLOT_SPEED(st->speed) | XHCI_SLOT_ROUTE(0) | XHCI_SLOT_LAST_CTX(dci);
    slot->dev_info2 = XHCI_SLOT_PORT(dev->port + 1);
    slot->tt_info = 0;

    ep->ep_info = XHCI_EP_INTERVAL(interval) | XHCI_EP_MULT(0);
    ep->ep_info2 = XHCI_EP_CERR(3) | XHCI_EP_TYPE(XHCI_EP_TYPE_INT_IN) | XHCI_EP_MAX_PKT(mps);
    ep->deq = st->int_tr_phys | XHCI_EP_DCS;
    ep->tx_info = XHCI_EP_AVG_TRB_LEN(mps);

    usb_wmb();

    xhci_trb_t trb;
    kmemset(&trb, 0, sizeof(trb));
    trb.params[0] = (u32)(st->in_ctx_phys & 0xFFFFFFFF);
    trb.params[1] = (u32)(st->in_ctx_phys >> 32);
    trb.status = 0;
    trb.control = XHCI_TRB_TYPE(XHCI_TRB_CONFIG_EP) | XHCI_TRB_SLOT_ID(st->slot_id);

    u32 cc = 0;
    int ret = xhci_cmd(xp, &trb, st->slot_id, &cc, NULL);
    x_dbg("[XHCI] ConfigEP cc="); x_dbg_hex(cc); x_dbg("\r\n");
    return ret;
}

static int xhci_configure_bulk_eps(xhci_priv_t *xp, xhci_slot_state_t *st,
                                   usb_device_t *dev) {
    if (!xp || !st || !dev ||
        (dev->ep_in.bmAttributes & 0x03u) != 0x02u ||
        (dev->ep_out.bmAttributes & 0x03u) != 0x02u ||
        !(dev->ep_in.bEndpointAddress & 0x80u) ||
        (dev->ep_out.bEndpointAddress & 0x80u))
        return -1;

    u8 in_num = dev->ep_in.bEndpointAddress & 0x0Fu;
    u8 out_num = dev->ep_out.bEndpointAddress & 0x0Fu;
    u8 in_dci = (u8)(2u * in_num + 1u);
    u8 out_dci = (u8)(2u * out_num);
    u16 in_mps = dev->ep_in.wMaxPacketSize & 0x07FFu;
    u16 out_mps = dev->ep_out.wMaxPacketSize & 0x07FFu;
    if (!in_num || !out_num || !in_mps || !out_mps ||
        in_dci > 31 || out_dci > 31)
        return -1;

    if (st->bulk_ep_cfg)
        return (st->bulk_in_dci == in_dci && st->bulk_out_dci == out_dci) ? 0 : -1;

    void *in_ring_v = NULL, *out_ring_v = NULL, *buf_v = NULL;
    st->bulk_in_tr_phys = xhci_alloc_dma(&in_ring_v);
    st->bulk_out_tr_phys = xhci_alloc_dma(&out_ring_v);
    st->bulk_buf_phys = xhci_alloc_dma(&buf_v);
    if (!st->bulk_in_tr_phys || !st->bulk_out_tr_phys || !st->bulk_buf_phys)
        return -1;
    st->bulk_in_tr = (xhci_trb_t*)in_ring_v;
    st->bulk_out_tr = (xhci_trb_t*)out_ring_v;
    st->bulk_buf = buf_v;
    st->bulk_in_enq = st->bulk_out_enq = 0;
    st->bulk_in_ccs = st->bulk_out_ccs = 1;
    xhci_ring_init(st->bulk_in_tr, st->bulk_in_tr_phys);
    xhci_ring_init(st->bulk_out_tr, st->bulk_out_tr_phys);

    int ctx_size = xp->csz ? 64 : 32;
    void *in_ctx = st->in_ctx;
    kmemset(in_ctx, 0, 4096);
    xhci_input_ctx_t *ictx = (xhci_input_ctx_t*)in_ctx;
    ictx->drop_flags = 0;
    ictx->add_flags = XHCI_SLOT_FLAG | (1u << in_dci) | (1u << out_dci);

    xhci_slot_ctx_t *slot = (xhci_slot_ctx_t*)(in_ctx + ctx_size);
    u8 last_dci = in_dci > out_dci ? in_dci : out_dci;
    slot->dev_info = XHCI_SLOT_SPEED(st->speed) | XHCI_SLOT_ROUTE(0) |
                     XHCI_SLOT_LAST_CTX(last_dci);
    slot->dev_info2 = XHCI_SLOT_PORT(dev->port + 1);

    xhci_ep_ctx_t *in_ep = (xhci_ep_ctx_t*)(in_ctx + (in_dci + 1u) * ctx_size);
    in_ep->ep_info = XHCI_EP_INTERVAL(0) | XHCI_EP_MULT(0);
    in_ep->ep_info2 = XHCI_EP_CERR(3) | XHCI_EP_TYPE(XHCI_EP_TYPE_BULK_IN) |
                      XHCI_EP_MAX_PKT(in_mps);
    in_ep->deq = st->bulk_in_tr_phys | XHCI_EP_DCS;
    in_ep->tx_info = XHCI_EP_AVG_TRB_LEN(in_mps);

    xhci_ep_ctx_t *out_ep = (xhci_ep_ctx_t*)(in_ctx + (out_dci + 1u) * ctx_size);
    out_ep->ep_info = XHCI_EP_INTERVAL(0) | XHCI_EP_MULT(0);
    out_ep->ep_info2 = XHCI_EP_CERR(3) | XHCI_EP_TYPE(XHCI_EP_TYPE_BULK_OUT) |
                       XHCI_EP_MAX_PKT(out_mps);
    out_ep->deq = st->bulk_out_tr_phys | XHCI_EP_DCS;
    out_ep->tx_info = XHCI_EP_AVG_TRB_LEN(out_mps);

    usb_wmb();
    xhci_trb_t cmd;
    kmemset(&cmd, 0, sizeof(cmd));
    cmd.params[0] = (u32)(st->in_ctx_phys & 0xFFFFFFFFu);
    cmd.params[1] = (u32)(st->in_ctx_phys >> 32);
    cmd.control = XHCI_TRB_TYPE(XHCI_TRB_CONFIG_EP) | XHCI_TRB_SLOT_ID(st->slot_id);
    u32 cc = 0;
    if (xhci_cmd(xp, &cmd, st->slot_id, &cc, NULL) < 0) {
        x_dbg("[XHCI] Configure bulk endpoints failed cc=");
        x_dbg_hex(cc); x_dbg("\r\n");
        return -1;
    }

    st->bulk_in_dci = in_dci;
    st->bulk_out_dci = out_dci;
    st->bulk_in_mps = in_mps;
    st->bulk_out_mps = out_mps;
    st->bulk_ep_cfg = true;
    return 0;
}

static int xhci_bulk_endpoint_transfer(usb_device_t *dev, int ep,
                                       void *data, int len) {
    if (!dev || !dev->hc || !dev->hc->priv || !data || len <= 0 || len > 4096)
        return -1;
    xhci_priv_t *xp = (xhci_priv_t*)dev->hc->priv;
    if (xhci_setup_slot(xp, dev) < 0) return -1;
    xhci_slot_state_t *st = &xp->slots[dev->hci_slot - 1];
    if (xhci_configure_bulk_eps(xp, st, dev) < 0) return -1;

    bool is_in = (ep & 0x80) != 0;
    u8 dci = is_in ? st->bulk_in_dci : st->bulk_out_dci;
    xhci_trb_t *ring = is_in ? st->bulk_in_tr : st->bulk_out_tr;
    u64 ring_phys = is_in ? st->bulk_in_tr_phys : st->bulk_out_tr_phys;
    int *enq = is_in ? &st->bulk_in_enq : &st->bulk_out_enq;
    u8 *ccs = is_in ? &st->bulk_in_ccs : &st->bulk_out_ccs;

    if (is_in) kmemset(st->bulk_buf, 0, (usize)len);
    else kmemcpy(st->bulk_buf, data, (usize)len);

    int trb_index = *enq;
    if (trb_index == XHCI_RING_SIZE - 1) trb_index = 0; /* Link TRB is not a TD */
    xhci_trb_t trb;
    kmemset(&trb, 0, sizeof(trb));
    trb.params[0] = (u32)(st->bulk_buf_phys & 0xFFFFFFFFu);
    trb.params[1] = (u32)(st->bulk_buf_phys >> 32);
    trb.status = XHCI_TRB_TR_LEN((u32)len) | XHCI_TRB_INTR_TARGET(0);
    trb.control = XHCI_TRB_TYPE(XHCI_TRB_NORMAL) | XHCI_TRB_IOC;
    xhci_ring_push(ring, enq, ccs, &trb);
    u64 want_ptr = ring_phys + (u64)trb_index * 16u;

    xhci_writel(xp->mmio_doorbell, st->slot_id * 4u, dci);
    usb_wmb();

    u32 cc = 0, remaining = 0;
    if (xhci_wait_event(xp, XHCI_TRB_TRANSFER_EV, st->slot_id, dci,
                        want_ptr, &cc, &remaining, 1000000) < 0)
        return -1;
    if (cc != XHCI_CC_SUCCESS && cc != XHCI_CC_SHORT_PKT)
        return -1;
    if (remaining > (u32)len) return -1;
    int transferred = len - (int)remaining;
    if (is_in && transferred > 0)
        kmemcpy(data, st->bulk_buf, (usize)transferred);
    return transferred;
}

int xhci_control_transfer(usb_device_t *dev, usb_setup_packet_t *setup, void *data, int len) {
    if (!dev || !dev->hc || !dev->hc->priv) return -1;
    xhci_priv_t *xp = (xhci_priv_t*)dev->hc->priv;

    /* SET_ADDRESS is handled internally by the Address Device command */
    if (setup->bRequest == 0x05 && (setup->bmRequestType & 0x60) == 0)
        return 0;

    if (xhci_setup_slot(xp, dev) < 0) {
        x_dbg("[XHCI] ctrl: no slot\r\n");
        return -1;
    }
    xhci_slot_state_t *st = &xp->slots[dev->hci_slot - 1];

    void *buf_virt = NULL;
    u64 buf_phys = 0;
    if (data && len > 0) {
        buf_phys = xhci_alloc_dma(&buf_virt);
        if (!buf_phys) return -1;
        if (!(setup->bmRequestType & USB_DIR_IN))
            kmemcpy(buf_virt, data, len);
        else
            kmemset(buf_virt, 0, len);
    }

    xhci_trb_t trb;

    kmemset(&trb, 0, sizeof(trb));
    trb.params[0] = *(u32*)setup;
    trb.params[1] = *(u32*)((u8*)setup + 4);
    trb.status = XHCI_TRB_TR_LEN(8) | XHCI_TRB_INTR_TARGET(0);
    trb.control = XHCI_TRB_TYPE(XHCI_TRB_SETUP) | XHCI_TRB_IDT;
    xhci_ring_push(st->ep0_tr, &st->ep0_enq, &st->ep0_ccs, &trb);

    if (len > 0) {
        kmemset(&trb, 0, sizeof(trb));
        trb.params[0] = (u32)(buf_phys & 0xFFFFFFFF);
        trb.params[1] = (u32)(buf_phys >> 32);
        u32 td_size = 0;
        if (setup->bmRequestType & USB_DIR_IN) {
            u32 mps = dev->max_packet0 ? dev->max_packet0 : 64;
            u32 npkt = (len + mps - 1) / mps;
            if (npkt > 1) td_size = (npkt - 1 > 31) ? 31 : (npkt - 1);
        }
        trb.status = XHCI_TRB_TR_LEN(len) | XHCI_TRB_TD_SIZE(td_size) | XHCI_TRB_INTR_TARGET(0);
        trb.control = XHCI_TRB_TYPE(XHCI_TRB_DATA_STAGE) |
                      ((setup->bmRequestType & USB_DIR_IN) ? XHCI_TRB_DIR_IN : 0) |
                      XHCI_TRB_ISP;
        xhci_ring_push(st->ep0_tr, &st->ep0_enq, &st->ep0_ccs, &trb);
    }

    u32 stat_idx = st->ep0_enq;
    kmemset(&trb, 0, sizeof(trb));
    trb.status = XHCI_TRB_INTR_TARGET(0);
    trb.control = XHCI_TRB_TYPE(XHCI_TRB_STATUS) | XHCI_TRB_IOC |
                  ((setup->bmRequestType & USB_DIR_IN) ? 0 : XHCI_TRB_DIR_IN);
    xhci_ring_push(st->ep0_tr, &st->ep0_enq, &st->ep0_ccs, &trb);
    u64 want_ptr = st->ep0_tr_phys +
                   ((stat_idx == XHCI_RING_SIZE - 1) ? 0 : stat_idx) * 16;

    xhci_writel(xp->mmio_doorbell, st->slot_id * 4, 1);
    usb_wmb();

    x_dbg("[XHCI] ctrl doorbell slot="); x_dbg_hex(st->slot_id);
    x_dbg(" ep0ring phys="); x_dbg_hex(st->ep0_tr_phys);
    x_dbg(" enq="); x_dbg_hex(st->ep0_enq); x_dbg("\r\n");
    u32 dcs_ep0 = xhci_readl(xp->mmio_op, XHCI_USBSTS);
    x_dbg("[XHCI] usbsts="); x_dbg_hex(dcs_ep0); x_dbg("\r\n");
    (void)dcs_ep0;

    u32 cc = 0, rem = 0;
    if (xhci_wait_event(xp, XHCI_TRB_TRANSFER_EV, st->slot_id, 1, want_ptr, &cc, &rem, 200000) < 0) {
        x_dbg("[XHCI] ctrl timeout\r\n");
        for (int i = 0; i < 8; i++) {
            xhci_event_trb_t *pe = &xp->evt_ring[i];
            (void)pe;
            x_dbg("[XHCI] evt["); x_dbg_hex(i); x_dbg("] ctrl=");
            x_dbg_hex(pe->control); x_dbg(" status="); x_dbg_hex(pe->status);
            x_dbg(" buf="); x_dbg_hex(pe->buffer); x_dbg("\r\n");
        }
        x_dbg("[XHCI] evt_deq="); x_dbg_hex(xp->evt_deq);
        x_dbg(" evt_ccs="); x_dbg_hex(xp->evt_ccs); x_dbg("\r\n");
        x_dbg("[XHCI] erdp="); x_dbg_hex(xhci_readq(xp->mmio_rt, XHCI_ERDP)); x_dbg("\r\n");
        if (buf_phys) xhci_free_dma(buf_phys);
        return -1;
    }

    if (buf_phys && data && len > 0 && (setup->bmRequestType & USB_DIR_IN)) {
        int xfer = len - (int)rem;
        if (xfer < 0) xfer = 0;
        if (xfer > len) xfer = len;
        kmemcpy(data, buf_virt, xfer);
    }
    if (buf_phys) xhci_free_dma(buf_phys);

    if (cc == XHCI_CC_SUCCESS || cc == XHCI_CC_SHORT_PKT)
        return 0;
    x_dbg("[XHCI] ctrl cc="); x_dbg_hex(cc); x_dbg("\r\n");
    return -1;
}

int xhci_bulk_transfer(usb_device_t *dev, int ep, void *data, int len, int toggle) {
    (void)toggle; // xHCI управляет toggle через кольцо TRB автоматически
    if (!dev || !dev->hc || !dev->hc->priv) return -1;
    if ((ep == dev->ep_in.bEndpointAddress && (dev->ep_in.bmAttributes & 0x03u) == 0x02u) ||
        (ep == dev->ep_out.bEndpointAddress && (dev->ep_out.bmAttributes & 0x03u) == 0x02u))
        return xhci_bulk_endpoint_transfer(dev, ep, data, len);
    xhci_priv_t *xp = (xhci_priv_t*)dev->hc->priv;

    if (xhci_setup_slot(xp, dev) < 0) return -1;
    xhci_slot_state_t *st = &xp->slots[dev->hci_slot - 1];

    u8 ep_num = ep & 0x0F;
    u8 dci = (ep & 0x80) ? 2 * ep_num + 1 : 2 * ep_num;
    bool is_in = (ep & 0x80) != 0;

    // Настраиваем endpoint, если ещё не настроен (твой код)
    if (!st->ep_int_cfg || st->int_ep_num != ep_num) {
        void *r_v = NULL, *b_v = NULL;
        st->int_tr_phys = xhci_alloc_dma(&r_v);
        st->int_buf_phys = xhci_alloc_dma(&b_v);
        if (!st->int_tr_phys || !st->int_buf_phys) return -1;
        st->int_tr = r_v;
        st->int_buf = b_v;
        xhci_ring_init(st->int_tr, st->int_tr_phys);
        st->int_enq = 0; st->int_ccs = 1;
        st->int_ep_num = ep_num;
        st->int_mps = dev->ep_in.wMaxPacketSize ? dev->ep_in.wMaxPacketSize : 8;
        st->int_interval = dev->ep_in.bInterval;

        if (xhci_configure_int_ep(xp, st, dev, ep_num, st->int_interval, st->int_mps) < 0) {
            x_dbg("[XHCI] int cfg failed\r\n");
            return -1;
        }
        st->ep_int_cfg = true;
    }

    // === ОТКАТ: ОДИН АРМИРОВАННЫЙ INT TRB (модель, рабочая в QEMU) ===
    // Если TRB уже висит - коротко допрашиваем его событие. По таймауту НЕ
    // сбрасываем pending: TRB остаётся в кольце, xHC сам ретраит (interrupt
    // EP), а данные просто придём на следующем вызове - ничего не теряется.
    xhci_trb_t trb;
    u32 itr_idx;
    u64 want_ptr;
    u32 cc = 0, rem = 0;
    bool got_data = false;
    int  xfer = 0;

    if (st->int_pending) {
        if (xhci_wait_event(xp, XHCI_TRB_TRANSFER_EV, st->slot_id,
                            st->int_dci, st->int_ev_ptr, &cc, &rem, 500) >= 0) {
            st->int_pending = false;
            if (is_in && data && len > 0) {
                xfer = st->int_len - (int)rem;
                if (xfer < 0) xfer = 0;
                if (xfer > st->int_len) xfer = st->int_len;
                kmemcpy(data, st->int_buf, xfer);
                got_data = true;
            }
        }
        /* таймаут: TRB всё ещё вооружён, событие догонит на следующем вызове */
    }

    if (!st->int_pending) {
        // Формируем и вешаем новый TRB (данные из st->int_buf забрали выше,
        // поэтому буфер можно переиспользовать)
        kmemset(&trb, 0, sizeof(trb));
        itr_idx = st->int_enq;
        trb.params[0] = (u32)(st->int_buf_phys & 0xFFFFFFFF);
        trb.params[1] = (u32)(st->int_buf_phys >> 32);
        trb.status = XHCI_TRB_TR_LEN(len) | XHCI_TRB_INTR_TARGET(0);
        trb.control = XHCI_TRB_TYPE(XHCI_TRB_NORMAL) |
                      (is_in ? XHCI_TRB_DIR_IN : 0) | XHCI_TRB_IOC;
        xhci_ring_push(st->int_tr, &st->int_enq, &st->int_ccs, &trb);

        want_ptr = st->int_tr_phys +
                   ((itr_idx == XHCI_RING_SIZE - 1) ? 0 : itr_idx) * 16;

        xhci_writel(xp->mmio_doorbell, st->slot_id * 4, dci);
        usb_wmb();

        st->int_pending = true;
        st->int_dci     = dci;
        st->int_len     = len;
        st->int_ev_ptr  = want_ptr;
    }

    if (got_data)
        return xfer;
    return -1;
}

int xhci_reset_port(usb_hci_t *hc, int port) {
    if (!hc || !hc->priv) return -1;
    xhci_priv_t *xp = (xhci_priv_t*)hc->priv;
    if (port < 0 || port >= xp->max_ports) return -1;

    u32 portsc = xhci_readl(xp->mmio_op, XHCI_PORTSC(port));
    if (!(portsc & XHCI_PSC_CCS)) return -1;

    xhci_writel(xp->mmio_op, XHCI_PORTSC(port), portsc | XHCI_PSC_PR);
    int tmo = 10000000;
    while (xhci_readl(xp->mmio_op, XHCI_PORTSC(port)) & XHCI_PSC_PR) {
        if (--tmo == 0) { x_dbg("[XHCI] Port reset timeout\r\n"); return -1; }
    }

    x_dbg("[XHCI] Port "); x_dbg_hex(port);
    x_dbg(" reset, speed=");
    x_dbg_hex(XHCI_PSC_SPEED(xhci_readl(xp->mmio_op, XHCI_PORTSC(port))));
    x_dbg("\r\n");
    return 0;
}

u8 xhci_port_speed(usb_hci_t *hc, int port) {
    if (!hc || !hc->priv) return 0xFFu;
    xhci_priv_t *xp = (xhci_priv_t*)hc->priv;
    if (port < 0 || port >= xp->max_ports) return 0xFFu;
    u8 raw = (u8)XHCI_PSC_SPEED(xhci_readl(xp->mmio_op, XHCI_PORTSC(port)));
    switch (raw) {
        case 1: return USB_SPEED_FULL;
        case 2: return USB_SPEED_LOW;
        case 3: return USB_SPEED_HIGH;
        case 4: return USB_SPEED_SUPER;
        default: return 0xFFu;
    }
}

int xhci_init(usb_hci_t *hc) {
    if (!hc || !hc->priv || !hc->mmio_virt) return -1;
    x_dbg("[XHCI] Init\r\n");
    xhci_priv_t *xp = (xhci_priv_t*)hc->priv;
    xp->mmio_cap = hc->mmio_virt;
    xp->cap_len = *(volatile u8*)xp->mmio_cap;
    if (xp->cap_len < 0x20u || xp->cap_len > 0x80u) {
        x_dbg("[XHCI] Invalid capability length=0x");
        x_dbg_hex(xp->cap_len); x_dbg("\r\n");
        return -1;
    }
    xp->mmio_op = hc->mmio_virt + xp->cap_len;
    xp->hcsparams1 = xhci_readl(xp->mmio_cap, XHCI_HCSPARAMS1);
    xp->hcsparams2 = xhci_readl(xp->mmio_cap, XHCI_HCSPARAMS2);
    xp->hccparams1 = xhci_readl(xp->mmio_cap, XHCI_HCCPARAMS1);
    xp->db_off = xhci_readl(xp->mmio_cap, XHCI_DBOFF) & ~3;
    xp->rt_off = xhci_readl(xp->mmio_cap, XHCI_RTSOFF) & ~0x1F;
    xp->mmio_doorbell = hc->mmio_virt + xp->db_off;
    xp->mmio_rt = hc->mmio_virt + xp->rt_off;
    xp->max_slots = XHCI_HCS1_MAX_SLOTS(xp->hcsparams1);
    xp->max_ports = XHCI_HCS1_MAX_PORTS(xp->hcsparams1);
    if (xp->max_slots <= 0 || xp->max_ports <= 0 ||
        xp->max_slots > 255 || xp->max_ports > 255 ||
        xp->db_off >= XHCI_MMIO_PAGES * 4096u ||
        xp->rt_off >= XHCI_MMIO_PAGES * 4096u ||
        xp->cap_len + XHCI_PORTSC(xp->max_ports - 1) + 4u >= XHCI_MMIO_PAGES * 4096u) {
        x_dbg("[XHCI] Invalid capability/resource limits\r\n");
        return -1;
    }
    xp->is_64bit = XHCI_HCC1_64BIT(xp->hccparams1) ? true : false;
    xp->csz = XHCI_HCC1_CSZ(xp->hccparams1) ? true : false;

    x_dbg("[XHCI] slots="); x_dbg_hex(xp->max_slots);
    x_dbg(" ports="); x_dbg_hex(xp->max_ports);
    x_dbg(" 64bit="); x_dbg_hex(xp->is_64bit);
    x_dbg(" csz="); x_dbg_hex(xp->csz); x_dbg("\r\n");

    u32 cmd = xhci_readl(xp->mmio_op, XHCI_USBCMD);
    if (cmd & XHCI_CMD_RUN) {
        xhci_writel(xp->mmio_op, XHCI_USBCMD, 0);
        int tmo = 1000000;
        while (!(xhci_readl(xp->mmio_op, XHCI_USBSTS) & XHCI_STS_HCH)) {
            if (--tmo == 0) { x_dbg("[XHCI] Halt timeout\r\n"); return -1; }
        }
    }

    xhci_writel(xp->mmio_op, XHCI_USBCMD, XHCI_CMD_HCRST);
    int tmo = 1000000;
    while (xhci_readl(xp->mmio_op, XHCI_USBCMD) & XHCI_CMD_HCRST) {
        if (--tmo == 0) { x_dbg("[XHCI] Reset timeout\r\n"); return -1; }
    }

    xp->cmd_ring_size = 64;
    void *cr_virt;
    xp->cmd_ring_phys = xhci_alloc_dma(&cr_virt);
    if (!xp->cmd_ring_phys) return -1;
    xp->cmd_ring = (xhci_trb_t*)cr_virt;
    xp->cmd_enq = 0;
    xp->cmd_ccs = 1;

    xp->evt_ring_size = 64;
    void *er_virt;
    xp->evt_ring_phys = xhci_alloc_dma(&er_virt);
    if (!xp->evt_ring_phys) return -1;
    xp->evt_ring = (xhci_event_trb_t*)er_virt;
    xp->evt_deq = 0;
    xp->evt_ccs = 1;

    void *erst_virt;
    xp->erst_phys = xhci_alloc_dma(&erst_virt);
    if (!xp->erst_phys) return -1;
    xp->erst = (xhci_erst_entry_t*)erst_virt;
    xp->erst[0].seg_addr_low = (u32)(xp->evt_ring_phys & 0xFFFFFFFF);
    xp->erst[0].seg_addr_high = (u32)(xp->evt_ring_phys >> 32);
    xp->erst[0].seg_size = xp->evt_ring_size;

    xp->num_scratchpad = XHCI_HCS2_MAX_SCR(xp->hcsparams2);
    if (xp->num_scratchpad > 0) {
        /* DCBAA[0] must point to a DMA-visible physical array of scratchpad
         * buffer addresses, not to a normal kernel-heap virtual pointer. */
        void *sp_array_virt = NULL;
        xp->scratchpad_array_phys = xhci_alloc_dma(&sp_array_virt);
        if (!xp->scratchpad_array_phys || !sp_array_virt ||
            xp->num_scratchpad > (int)(4096u / sizeof(u64)))
            return -1;
        xp->scratchpad = (u64*)sp_array_virt;
        for (int i = 0; i < xp->num_scratchpad; i++) {
            void *sv = NULL;
            u64 sp_phys = xhci_alloc_dma(&sv);
            if (!sp_phys || !sv) return -1;
            xp->scratchpad[i] = sp_phys;
        }
    }

    usb_wmb();

    void *dcbaa_virt;
    xp->dcbaa_phys = xhci_alloc_dma(&dcbaa_virt);
    if (!xp->dcbaa_phys) return -1;
    xp->dcbaa = (u64*)dcbaa_virt;
    kmemset(xp->dcbaa, 0, 4096);

    if (xp->num_scratchpad > 0)
        xp->dcbaa[0] = xp->scratchpad_array_phys;

    xhci_writeq(xp->mmio_op, XHCI_DCBAAP, xp->dcbaa_phys);
    usb_wmb();

    u64 crcr = xp->cmd_ring_phys | xp->cmd_ccs;
    xhci_writeq(xp->mmio_op, XHCI_CRCR, crcr);
    usb_wmb();

    xhci_writel(xp->mmio_rt, XHCI_ERSTSZ, 1);
    usb_wmb();
    xhci_writeq(xp->mmio_rt, XHCI_ERSTBA, xp->erst_phys);
    usb_wmb();
    xhci_writeq(xp->mmio_rt, XHCI_ERDP, xp->evt_ring_phys);
    usb_wmb();

    xhci_writel(xp->mmio_op, XHCI_CONFIG, xp->max_slots);
    usb_wmb();

    cmd = xhci_readl(xp->mmio_op, XHCI_USBCMD);
    cmd |= XHCI_CMD_RUN;
    xhci_writel(xp->mmio_op, XHCI_USBCMD, cmd);
    usb_wmb();

    tmo = 10000000;
    while (xhci_readl(xp->mmio_op, XHCI_USBSTS) & XHCI_STS_HCH) {
        if (--tmo == 0) { x_dbg("[XHCI] Start timeout\r\n"); return -1; }
    }

    for (int i = 0; i < xp->max_ports; i++) {
        u32 portsc = xhci_readl(xp->mmio_op, XHCI_PORTSC(i));
        if (!(portsc & XHCI_PSC_PP)) {
            portsc |= XHCI_PSC_PP;
            xhci_writel(xp->mmio_op, XHCI_PORTSC(i), portsc);
        }
    }

    x_dbg("[XHCI] Ready\r\n");
    return 0;
}

int xhci_probe(usb_hci_t *hc, pci_device_t *pci) {
    if (!hc || !pci || pci->class_code != 0x0C ||
        pci->subclass != 0x03 || pci->prog_if != 0x30)
        return -1;

    u32 bar0 = pci->bar[0];
    if (!bar0 || (bar0 & 1u)) {
        x_dbg("[XHCI] Invalid/IO BAR0=0x"); x_dbg_hex(bar0); x_dbg("\r\n");
        return -1;
    }

    u32 bar_type = (bar0 >> 1) & 3u;
    if (bar_type != 0u && bar_type != 2u) {
        x_dbg("[XHCI] Unsupported BAR0 type=0x"); x_dbg_hex(bar_type); x_dbg("\r\n");
        return -1;
    }

    u64 mmio_phys = (u64)(bar0 & ~0x0Fu);
    if (bar_type == 2u)
        mmio_phys |= (u64)pci->bar[1] << 32;
    if (!mmio_phys) {
        x_dbg("[XHCI] BAR0 resolved to physical zero\r\n");
        return -1;
    }

    /* Enable PCI memory decoding and bus mastering before touching registers. */
    u32 cmd = pci_read_config(pci->bus, pci->dev, pci->func, PCI_REG_COMMAND);
    cmd |= 2u | 4u;
    pci_write_config(pci->bus, pci->dev, pci->func, PCI_REG_COMMAND, cmd);
    u32 cmd_check = pci_read_config(pci->bus, pci->dev, pci->func, PCI_REG_COMMAND);
    if ((cmd_check & 2u) == 0) {
        x_dbg("[XHCI] PCI memory decode could not be enabled\r\n");
        return -1;
    }

    u64 mmio_page = mmio_phys & ~0xFFFULL;
    u64 mmio_offset = mmio_phys & 0xFFFULL;
    x_dbg("[XHCI] BAR0 phys=0x"); x_dbg_hex(mmio_phys);
    x_dbg(" map=" ); x_dbg_hex(mmio_page); x_dbg("\r\n");
    if (xhci_map_mmio(mmio_page) < 0) {
        x_dbg("[XHCI] MMIO mapping failed; controller skipped\r\n");
        return -1;
    }

    hc->type = HCI_XHCI;
    hc->mmio_base = mmio_phys;
    hc->num_ports = 0;
    hc->mmio_virt = (void*)(XHCI_MMIO_VADDR + mmio_offset);
    hc->bus = pci->bus;
    hc->dev = pci->dev;
    hc->func = pci->func;
    hc->irq = pci->irq_line;

    xhci_priv_t *xp = (xhci_priv_t*)kmalloc(sizeof(xhci_priv_t));
    if (!xp) return -1;
    kmemset(xp, 0, sizeof(xhci_priv_t));
    hc->priv = xp;

    int ret = xhci_init(hc);
    if (ret == 0) {
        xhci_priv_t *xp2 = (xhci_priv_t*)hc->priv;
        hc->num_ports = xp2->max_ports;
    }
    return ret;
}
