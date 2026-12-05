#include "process.h"
#include "syscall.h"
#include "paging.h"
#include "gdt.h"
#include <vga.h>
#include <timer.h>
#include <string.h>
#include <mm.h>
#include <io.h>
#include <user_copy.h>

static process_t processes[MAX_PROCESSES];
static int next_pid = 1;
static int current_pid = 0;
static int schedule_index = 0;
u64 g_syscall_kernel_rsp = 0;
static int g_fg_pid = 0;
static int g_fg_pids[MAX_PROCESSES];
static int g_fg_count = 0;

extern void syscall_entry(void);

void process_init(void) {
    kmemset(processes, 0, sizeof(processes));
    processes[0].pid = 0;
    processes[0].ppid = 0;
    kstrcpy(processes[0].name, "kernel");
    processes[0].state = PROC_RUNNING;
    processes[0].in_use = true;
    processes[0].is_user = false;
    processes[0].uid = 0;
    processes[0].gid = 0;
    processes[0].euid = 0;
    processes[0].egid = 0;
    current_pid = 0;
    next_pid = 1;
    vga_putln("[PROC] Process manager initialized", ATTR_DEFAULT);
}

process_t* process_get_current(void) {
    if (current_pid < 0 || current_pid >= MAX_PROCESSES) return NULL;
    if (!processes[current_pid].in_use) return NULL;
    return &processes[current_pid];
}

process_t* process_get_by_index(int index) {
    if (index < 0 || index >= MAX_PROCESSES) return NULL;
    if (!processes[index].in_use) return NULL;
    return &processes[index];
}

int process_count(void) {
    int n = 0;
    for (int i = 0; i < MAX_PROCESSES; i++)
        if (processes[i].in_use) n++;
    return n;
}

process_t* process_find_slot(void) {
    for (int i = 1; i < MAX_PROCESSES; i++) {
        if (!processes[i].in_use) {
            kmemset(&processes[i], 0, sizeof(process_t));
            return &processes[i];
        }
    }
    return NULL;
}

int process_find_pid(int pid) {
    for (int i = 1; i < MAX_PROCESSES; i++) {
        if (processes[i].in_use && processes[i].pid == pid)
            return i;
    }
    return -1;
}

int process_kill(int pid, int sig) {
    int idx = process_find_pid(pid);
    if (idx < 0) return -1;
    process_t *p = &processes[idx];
    if (p->state == PROC_ZOMBIE) return 0;
    if (sig == SIGINT || sig == SIGTSTP) {
        p->pending_signal = sig;
        return 0;
    }
    if (sig == SIGCONT) {
        if (p->state == PROC_STOPPED) p->state = PROC_READY;
        p->pending_signal = 0;
        return 0;
    }
    p->state = PROC_ZOMBIE;
    p->exit_code = -1;
    process_clear_foreground_pid(pid);
    return 0;
}

void process_set_foreground_group(const int *pids, int count) {
    g_fg_count = 0;
    g_fg_pid = 0;
    kmemset(g_fg_pids, 0, sizeof(g_fg_pids));
    if (!pids || count <= 0) return;
    if (count > MAX_PROCESSES) count = MAX_PROCESSES;
    for (int i = 0; i < count; i++) {
        int pid = pids[i];
        if (pid <= 0 || process_find_pid(pid) < 0) continue;
        g_fg_pids[g_fg_count++] = pid;
    }
    if (g_fg_count > 0) g_fg_pid = g_fg_pids[0];
}

void process_set_foreground(int pid) {
    if (pid <= 0) {
        process_set_foreground_group(NULL, 0);
        return;
    }
    int one = pid;
    process_set_foreground_group(&one, 1);
}

int process_get_foreground(void) {
    return g_fg_pid;
}

int process_is_foreground(int pid) {
    if (pid <= 0) return 0;
    for (int i = 0; i < g_fg_count; i++)
        if (g_fg_pids[i] == pid) return 1;
    return 0;
}

void process_clear_foreground_pid(int pid) {
    if (pid <= 0) return;
    int w = 0;
    for (int i = 0; i < g_fg_count; i++) {
        if (g_fg_pids[i] != pid)
            g_fg_pids[w++] = g_fg_pids[i];
    }
    for (int i = w; i < g_fg_count; i++) g_fg_pids[i] = 0;
    g_fg_count = w;
    g_fg_pid = g_fg_count > 0 ? g_fg_pids[0] : 0;
}

void process_signal_foreground(int sig) {
    if (g_fg_count <= 0) return;
    for (int i = 0; i < g_fg_count; i++) {
        int idx = process_find_pid(g_fg_pids[i]);
        if (idx < 0) continue;
        process_t *p = &processes[idx];
        if (!p->in_use || p->state == PROC_ZOMBIE) continue;
        if (sig == SIGKILL || sig == SIGINT) {
            p->state = PROC_ZOMBIE;
            p->exit_code = (sig == SIGINT) ? -128 : -1;
        } else if (sig == SIGTSTP) {
            p->state = PROC_STOPPED;
        } else {
            p->pending_signal = sig;
        }
    }
}

int process_alloc_pid(void) {
    return next_pid++;
}

u64 process_alloc_kernel_stack(void) {
    u64 pages = (PROCESS_STACK + PAGE_SIZE - 1) / PAGE_SIZE;
    u64 phys = phys_alloc_pages(pages);
    if (!phys) return 0;
    u64 virt = (u64)PHYS_TO_VIRT(phys);
    return virt + PROCESS_STACK;
}

u64 process_kernel_stack_pages(void) {
    return (PROCESS_STACK + PAGE_SIZE - 1) / PAGE_SIZE;
}

int process_create(const char *name, void (*entry)(void)) {
    process_t *p = process_find_slot();
    if (!p) return -1;
    p->pid = next_pid++;
    p->ppid = current_pid;
    kstrncpy(p->name, name, 63);
    p->state = PROC_READY;
    p->in_use = true;
    p->is_user = false;
    p->kernel_rsp = process_alloc_kernel_stack();
    if (!p->kernel_rsp) { p->in_use = false; return -1; }
    p->context.rip = (u64)entry;
    p->context.rsp = p->kernel_rsp - 16;
    kstrcpy(p->cwd, "/");
    p->context.rflags = 0x202;
    p->context.cs = GDT_KERNEL_CODE;
    p->context.ss = GDT_KERNEL_DATA;
    return p->pid;
}

int process_create_user(const char *name, u64 entry, u64 rsp, u64 pml4) {
    process_t *p = process_find_slot();
    if (!p) return -1;
    p->pid = next_pid++;
    p->ppid = current_pid;
    kstrncpy(p->name, name, 63);
    p->state = PROC_READY;
    p->in_use = true;
    p->is_user = true;
    p->is_foreground = false;
    p->brk = rsp & ~0xFFFULL;
    p->mmap_next = 0x60000000;
    p->uid = 1000;
    p->gid = 1000;
    p->euid = 1000;
    p->egid = 1000;
    p->kernel_rsp = process_alloc_kernel_stack();
    if (!p->kernel_rsp) { p->in_use = false; return -1; }
    p->pml4 = pml4;
    p->user_entry = entry;
    p->user_rsp = rsp;
    p->context.rip = entry;
    p->context.rsp = rsp;
    p->context.cs = 0x1B;
    kstrcpy(p->cwd, "/home/live");
    p->context.ss = 0x23;
    p->context.rflags = 0x202;
    return p->pid;
}

void process_set_current_index(int idx) {
    if (idx < 0 || idx >= MAX_PROCESSES) return;
    if (!processes[idx].in_use) return;
    current_pid = idx;
}

int process_get_current_index(void) {
    return current_pid;
}

/* Кадр вне диапазона RAM — это device/MMIO (например фреймбуфер),
 * отображённый в несколько процессов. Освобождать его нельзя. */
static int phys_addr_is_ram(u64 phys) {
    mem_info_t *minfo = mm_get_info();
    u64 max_phys = minfo->phys.base_addr + (minfo->phys.total_pages * PAGE_SIZE);
    return phys >= minfo->phys.base_addr && phys < max_phys;
}

static void reap_free_frame(u64 phys) {
    if (!phys_addr_is_ram(phys)) return;   /* device/разделяемая страница */
    phys_free_page(phys);
}

void reap_walk_pml4(u64 pml4) {
    u64 *pml4_v = (u64*)PHYS_TO_VIRT(pml4);
    for (int pml4i = 0; pml4i < 256; pml4i++) {
        if (!(pml4_v[pml4i] & PAGE_PRESENT)) continue;
        u64 pdp_phys = pml4_v[pml4i] & PAGE_ADDR_MASK;
        u64 *pdp_v = (u64*)PHYS_TO_VIRT(pdp_phys);
        for (int pdpi = 0; pdpi < 512; pdpi++) {
            if (!(pdp_v[pdpi] & PAGE_PRESENT)) continue;
            if (pdp_v[pdpi] & PAGE_PS) {
                reap_free_frame(pdp_v[pdpi] & PAGE_ADDR_MASK);
                continue;
            }
            u64 pd_phys = pdp_v[pdpi] & PAGE_ADDR_MASK;
            u64 *pd_v = (u64*)PHYS_TO_VIRT(pd_phys);
            for (int pdi = 0; pdi < 512; pdi++) {
                if (!(pd_v[pdi] & PAGE_PRESENT)) continue;
                if (pd_v[pdi] & PAGE_PS) {
                    reap_free_frame(pd_v[pdi] & PAGE_ADDR_MASK);
                    continue;
                }
                u64 pt_phys = pd_v[pdi] & PAGE_ADDR_MASK;
                u64 *pt_v = (u64*)PHYS_TO_VIRT(pt_phys);
                for (int pti = 0; pti < 512; pti++) {
                    if (!(pt_v[pti] & PAGE_PRESENT)) continue;
                    reap_free_frame(pt_v[pti] & PAGE_ADDR_MASK);
                }
                phys_free_page(pt_phys);
            }
            phys_free_page(pd_phys);
        }
        phys_free_page(pdp_phys);
    }
    phys_free_page(pml4);
}

void process_reap(int pid) {
    for (int i = 1; i < MAX_PROCESSES; i++) {
        process_t *p = &processes[i];
        if (p->in_use && p->pid == pid) {
            if (p->files)
                vfs_proc_files_release(p);
            if (p->kernel_rsp)
                phys_free_pages(VIRT_TO_PHYS(p->kernel_rsp - PROCESS_STACK),
                                process_kernel_stack_pages());
            if (p->is_user && p->pml4)
                reap_walk_pml4(p->pml4);
            kmemset(p, 0, sizeof(process_t));
            return;
        }
    }
}

void process_exit(int code) {
    process_t *cur = process_get_current();
    if (!cur || cur->pid == 0) return;
    cur->state = PROC_ZOMBIE;
    cur->exit_code = code;
    process_clear_foreground_pid(cur->pid);
    vga_puts("[PROC] Process exiting: ", ATTR_DEFAULT);
    vga_putln(cur->name, ATTR_DEFAULT);
    schedule();
}

void schedule(void) {
    int start = schedule_index;
    do {
        schedule_index = (schedule_index + 1) % MAX_PROCESSES;
        if (schedule_index == 0) schedule_index = 1;
        process_t *p = &processes[schedule_index];
        if (p->in_use && p->state == PROC_READY) {
            int old_pid = current_pid;
            process_t *old = &processes[old_pid];
            current_pid = schedule_index;
            p->state = PROC_RUNNING;
            if (old_pid != current_pid && old->state != PROC_ZOMBIE)
                old->state = PROC_READY;
            return;
        }
    } while (schedule_index != start);
}

/* Demand-map anonymous private VM ranges on the first user-mode access.
   error_code uses the x86 page-fault layout: P=bit0, W=bit1, U=bit2,
   I/D=bit4 on CPUs that report it. */
int process_resolve_user_page_fault(u64 addr, u64 error_code) {
    process_t *cur = process_get_current();
    if (!cur || !cur->is_user) return 0;
    if (!(error_code & 0x4) || (error_code & 0x1)) return 0;

    u64 page_addr = addr & ~((u64)PAGE_SIZE - 1);
    if (page_addr >= USER_TASK_SIZE) return 0;

    for (int i = 0; i < PROCESS_MAX_VM_REGIONS; i++) {
        process_vm_region_t *r = &cur->vm_regions[i];
        if (!r->active || !r->lazy) continue;
        if (addr < r->base || addr - r->base >= r->length) continue;

        if ((error_code & 0x2) && !(r->prot & 0x2)) return 0;
        if ((error_code & 0x10) && !(r->prot & 0x4)) return 0;

        /* A parallel/re-entrant mapping may already have populated the leaf. */
        if (paging_virt_to_phys(cur->pml4, page_addr)) return 1;
        u64 phys = phys_alloc_page();
        if (!phys) return 0;
        kmemset(PHYS_TO_VIRT(phys), 0, PAGE_SIZE);
        u64 pflags = PAGE_PRESENT | PAGE_USER;
        if (r->prot & 0x2) pflags |= PAGE_WRITE;
        paging_map_page(cur->pml4, page_addr, phys, pflags);
        u64 mapped = paging_virt_to_phys(cur->pml4, page_addr);
        if (!mapped || (mapped & PAGE_ADDR_MASK) != phys) {
            /* The leaf could not be installed (for example, page-table OOM). */
            phys_free_page(phys);
            return 0;
        }
        return 1;
    }
    return 0;
}

void process_yield(void) {
    process_t *cur = process_get_current();
    if (!cur || cur->pid == 0) return;

    int start = schedule_index;
    int chosen = -1;
    do {
        schedule_index = (schedule_index + 1) % MAX_PROCESSES;
        if (schedule_index == 0) schedule_index = 1;
        process_t *p = &processes[schedule_index];
        if (p->in_use && p->state == PROC_READY) { chosen = schedule_index; break; }
    } while (schedule_index != start);

    if (chosen < 0) { cur->state = PROC_RUNNING; return; }

    /* A sleeper must remain PROC_SLEEPING so the timer can wake it.
       Ordinary pipe/blocking waits become PROC_BLOCKED. */
    if (cur->state != PROC_SLEEPING && cur->state != PROC_STOPPED)
        cur->state = PROC_BLOCKED;
    current_pid = chosen;
    process_t *next = &processes[chosen];
    next->state = PROC_RUNNING;

    /* Cooperative switch: save our kernel resume point, jump into next.
       Returns here only when this process is woken and rescheduled. */
    process_block_switch(&cur->yield_rsp, next);

    cur->yield_rsp = 0;
    cur->state = PROC_RUNNING;
}

static u64 process_sleep_ticks(u64 ms) {
    if (ms == 0) return 0;
    u64 hz = timer_freq();
    if (hz == 0) hz = 100;
    /* timer_ticks() advances once per PIT tick. Convert milliseconds to
       ticks correctly: ms * Hz / 1000 (the old code used the inverse). */
    u64 ticks = (ms * hz + 999) / 1000;
    return ticks ? ticks : 1;
}

void process_sleep(u64 ms) {
    process_t *cur = process_get_current();
    if (!cur || cur->pid == 0) return;
    u64 ticks = process_sleep_ticks(ms);
    if (ticks == 0) return;
    cur->sleep_until = timer_ticks() + ticks;
    cur->state = PROC_SLEEPING;

    /* Actually block the caller. process_yield preserves PROC_SLEEPING so
       process_tick() can wake it when sleep_until is reached. */
    process_yield();
}

void process_tick(void) {
    u64 now = timer_ticks();
    for (int i = 1; i < MAX_PROCESSES; i++) {
        process_t *p = &processes[i];
        if (!p->in_use) continue;
        if (p->state == PROC_SLEEPING && now >= p->sleep_until)
            p->state = PROC_READY;
        if (p->pending_signal == SIGINT) {
            p->pending_signal = 0;
            p->state = PROC_ZOMBIE;
            p->exit_code = -128;
            process_clear_foreground_pid(p->pid);
        } else if (p->pending_signal == SIGTSTP) {
            p->pending_signal = 0;
            p->state = PROC_STOPPED;
            process_clear_foreground_pid(p->pid);
        }
    }
}

/* Event-driven wake for cooperative-blocked processes. Called when a pipe
   becomes readable/writable (data or space appeared). Waking all BLOCKED
   processes is safe: each retries its blocking condition and re-blocks if
   still blocked. It is also safe on the timer tick path because each woken process
   retries its blocking condition and re-blocks when needed. */
void process_wake_blocked(void) {
    for (int i = 1; i < MAX_PROCESSES; i++) {
        if (processes[i].in_use && processes[i].state == PROC_BLOCKED)
            processes[i].state = PROC_READY;
    }
}

static void ctx_to_frame(process_context_t *ctx, u64 *frame) {
    
    
    
    frame[0]  = ctx->r15;
    frame[1]  = ctx->r14;
    frame[2]  = ctx->r13;
    frame[3]  = ctx->r12;
    frame[4]  = ctx->r11;
    frame[5]  = ctx->r10;
    frame[6]  = ctx->r9;
    frame[7]  = ctx->r8;
    frame[8]  = ctx->rsi;
    frame[9]  = ctx->rdi;
    frame[10] = ctx->rbp;
    frame[11] = ctx->rdx;
    frame[12] = ctx->rcx;
    frame[13] = ctx->rbx;
    frame[14] = ctx->rax;
    frame[15] = ctx->rip;
    frame[16] = ctx->cs;
    frame[17] = ctx->rflags;
    frame[18] = ctx->rsp;
    frame[19] = ctx->ss;
}

static void frame_to_ctx(u64 *frame, process_context_t *ctx) {
    ctx->r15 = frame[0];
    ctx->r14 = frame[1];
    ctx->r13 = frame[2];
    ctx->r12 = frame[3];
    ctx->r11 = frame[4];
    ctx->r10 = frame[5];
    ctx->r9  = frame[6];
    ctx->r8  = frame[7];
    ctx->rsi = frame[8];
    ctx->rdi = frame[9];
    ctx->rbp = frame[10];
    ctx->rdx = frame[11];
    ctx->rcx = frame[12];
    ctx->rbx = frame[13];
    ctx->rax = frame[14];
    ctx->rip = frame[15];
    ctx->cs  = frame[16];
    ctx->rflags = frame[17];
    ctx->rsp = frame[18];
    ctx->ss  = frame[19];
}

/* Build an iret-compatible resume frame in the caller-provided storage.
   The storage may be the current IRQ/syscall frame or scratch space reserved
   by process_block_switch. Never use kernel_rsp - constant here: that can
   overlap an active kernel call stack. */
u64 process_build_next_frame(u64 *frame, process_t *next) {
    if (!next || !next->in_use) return 0;

    if (next->yield_rsp != 0) {
        gdt_set_tss_rsp0(next->kernel_rsp);
        paging_set_cr3(next->pml4);
        return next->yield_rsp | 1ULL;
    }

    ctx_to_frame(&next->context, frame);
    gdt_set_tss_rsp0(next->kernel_rsp);
    if (next->is_user)
        paging_set_cr3(next->pml4);
    return (u64)frame;
}

u64 irq_tick_schedule(u64 *frame) {
    process_t *cur = process_get_current();

    if (cur && cur->in_use && cur->pid > 0) {
        if (cur->pending_signal == SIGINT) {
            cur->pending_signal = 0;
            cur->state = PROC_ZOMBIE;
            cur->exit_code = -128;
            process_clear_foreground_pid(cur->pid);
        }
        frame_to_ctx(frame, &cur->context);
    }

    timer_tick();

    int old_idx = current_pid;
    schedule();

    if (current_pid == old_idx)
        return (u64)frame;

    process_t *next = process_get_current();
    if (!next || !next->in_use) {
        current_pid = old_idx;
        return (u64)frame;
    }

    u64 new_frame_val = process_build_next_frame(frame, next);

    if (cur->state != PROC_ZOMBIE)
        cur->state = PROC_READY;

    return new_frame_val;
}

u64 schedule_exit(u64 *frame) {
    int old_idx = current_pid;

    schedule();

    if (current_pid == old_idx)
        return 0;

    process_t *next = process_get_current();
    if (!next || !next->in_use) {
        current_pid = old_idx;
        return 0;
    }

    u64 new_frame_val = process_build_next_frame(frame, next);
    return new_frame_val;
}
