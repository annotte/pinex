
#include "timer.h"
#include <vga.h>
#include "../../include/io.h"
#include "../../include/string.h"
#include "../../core/process.h"
#include "../../core/paging.h"
extern void mouse_poll_usb(void);
extern void mouse_poll_ps2(void);
extern void mouse_ps2_stall_report(void);
extern void kbd_poll(void);
extern void net_poll(void);
#define PIT_CHANNEL_0 0x40
#define PIT_COMMAND 0x43

volatile u64 tick_count = 0;
volatile u32 timer_fired = 0;
static u32 pit_divisor = 11931;
static u32 pit_ticks_per_uptime = 0;

void isr_exception_handler(u64 vector, u64 error_code, void* frame);

static u16 pit_read_counter(void) {
    outb(PIT_COMMAND, 0x00);
    u8 low = inb(PIT_CHANNEL_0);
    u8 high = inb(PIT_CHANNEL_0);
    return (u16)((high << 8) | low);
}

void timer_init(u32 frequency) {
    if (frequency == 0) frequency = 100;
    
    pit_divisor = 1193182UL / frequency;
    pit_ticks_per_uptime = 1193182UL / frequency;

    outb(PIT_COMMAND, 0x36);
    io_wait();
    outb(PIT_CHANNEL_0, (u8)(pit_divisor & 0xFF));
    io_wait();
    outb(PIT_CHANNEL_0, (u8)((pit_divisor >> 8) & 0xFF));
}

void timer_tick(void) {
    tick_count++;
    timer_fired = 1;
    process_tick();
    mouse_poll_usb();
    kbd_poll();
    mouse_poll_ps2();
    mouse_ps2_stall_report();
    net_poll();
    process_wake_blocked();
}
    u64 timer_ticks(void) {
    return tick_count;
}

u32 timer_freq(void) {
    if (pit_divisor == 0) return 100;
    return 1193182UL / pit_divisor;
}

typedef struct {
    u64 rip, cs, rflags, rsp, ss;
} __attribute__((packed)) isr_frame_t;

static void exc_dbg(char c) {
    int timeout = 100000;
    while (!(inb(0x3F8 + 5) & 0x20) && timeout--);
    if (timeout >= 0) outb(0x3F8, c);
}
static void exc_dbg_s(const char *s) {
    while (*s) exc_dbg(*s++);
}
static void exc_dbg_hex(u64 v) {
    char buf[19] = "0x0000000000000000";
    for (int i = 17; i >= 2; i--) {
        buf[i] = "0123456789ABCDEF"[v & 0xF];
        v >>= 4;
    }
    for (int i = 0; buf[i]; i++) exc_dbg(buf[i]);
}
void isr_exception_handler(u64 vector, u64 error_code, void* frame) {
    isr_frame_t *f = (isr_frame_t*)frame;

    /* Resolve user-space copy-on-write and lazy anonymous mmap faults before
       taking the diagnostic/fatal exception path. Returning lets iretq retry
       the faulting instruction with the repaired mapping. */
    if (vector == 14 && (error_code & 0x4)) {
        u64 fault_addr;
        __asm__ volatile("mov %%cr2, %0" : "=r"(fault_addr));
        process_t *cur = process_get_current();
        if (cur && cur->is_user) {
            if ((error_code & 0x3) == 0x3 &&
                paging_handle_cow_fault(cur->pml4, fault_addr))
                return;
            if (!(error_code & 0x1) &&
                process_resolve_user_page_fault(fault_addr, error_code))
                return;
        }
    }

    vga_report_exception(vector, f->rip, error_code);
    exc_dbg_s("\r\n[EXCEPTION] ");
    exc_dbg_hex(vector);
    exc_dbg_s(" RIP=");
    exc_dbg_hex(f->rip);
    exc_dbg_s(" ERR=");
    exc_dbg_hex(error_code);
    {
        /* The isr_common asm pushed rax..r15 below the iretq frame:
             rsp+136 = rip, rsp+128 = err, rsp+112 = rax, ..., rsp+0 = r15.
           frame points at RIP; so fp[-3]=rax .. fp[-16]=r15. */
        u64 *fp = (u64*)frame;
        exc_dbg_s(" RAX="); exc_dbg_hex(fp[-3]);
        exc_dbg_s(" RBX="); exc_dbg_hex(fp[-4]);
        exc_dbg_s(" RCX="); exc_dbg_hex(fp[-5]);
        exc_dbg_s(" RDX="); exc_dbg_hex(fp[-6]);
        exc_dbg_s(" RBP="); exc_dbg_hex(fp[-7]);
        exc_dbg_s(" RDI="); exc_dbg_hex(fp[-8]);
        exc_dbg_s(" RSI="); exc_dbg_hex(fp[-9]);
        exc_dbg_s(" R8=");  exc_dbg_hex(fp[-10]);
        exc_dbg_s(" R15="); exc_dbg_hex(fp[-17]);
    }
    {
        extern process_t* process_get_current(void);
        extern int current_pid;
        process_t *ep = process_get_current();
        if (ep) {
            exc_dbg_s(" PID="); exc_dbg_hex((u64)ep->pid);
            exc_dbg_s(" krs="); exc_dbg_hex(ep->kernel_rsp);
            if (ep->yield_rsp) { exc_dbg_s(" yrs="); exc_dbg_hex(ep->yield_rsp); }
        }
        exc_dbg_s(" CS="); exc_dbg_hex(f->cs);
        exc_dbg_s(" BYTES=");
        for (int b = 0; b < 16; b++) {
            u8 byte = *(u8*)(f->rip + b);
            exc_dbg_hex(byte);
            exc_dbg(' ');
        }
        exc_dbg_s(" RSP=");
        exc_dbg_hex(f->rsp);
        exc_dbg_s(" STACK=");
        u64 *sp = (u64*)f->rsp;
        for (int i = 0; i < 12; i++) {
            exc_dbg_hex(sp[i]);
            exc_dbg(' ');
        }
    }
    if (vector == 14) {
        u64 cr2;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        exc_dbg_s(" CR2=");
        exc_dbg_hex(cr2);
        exc_dbg_s(" P=");
        exc_dbg_hex(error_code & 1);
        exc_dbg_s(" W=");
        exc_dbg_hex((error_code >> 1) & 1);
        exc_dbg_s(" U=");
        exc_dbg_hex((error_code >> 2) & 1);
    }
    exc_dbg_s("\r\n");
    for(;;) {
        __asm__ volatile("hlt");
    }
}

u32 timer_is_working(void) {
    return timer_fired;
}

u64 timer_uptime_sec(void) {
    return tick_count / timer_freq();
}

u64 timer_uptime_ms(void) {
    return (tick_count * 1000) / timer_freq();
}

void timer_uptime(u64* hours, u64* minutes, u64* seconds, u64* ms) {
    u64 total_ms = timer_uptime_ms();

    *ms = total_ms % 1000;
    total_ms /= 1000;

    *seconds = total_ms % 60;
    total_ms /= 60;

    *minutes = total_ms % 60;
    total_ms /= 60;

    *hours = total_ms;
}

void timer_sleep_ms(u32 ms) {
    if (ms == 0) return;
    u32 freq = timer_freq();
    if (freq == 0) freq = 100;
    u64 start = tick_count;
    u64 target = ((u64)ms * freq) / 1000;
    while (tick_count < start + target) {
        __asm__ volatile("hlt");
    }
}
