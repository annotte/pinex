#ifndef PROCESS_H
#define PROCESS_H

#include <types.h>
#include <vfs.h>
#define PROC_MAX_FD 16
#define PROCESS_MAX_VM_REGIONS 32
#define MAX_PROCESSES   16
#define PROCESS_STACK   0x100000

#define PROC_CREATED    0
#define PROC_READY      1
#define PROC_RUNNING    2
#define PROC_SLEEPING   3
#define PROC_ZOMBIE     4
#define PROC_BLOCKED    5
#define PROC_STOPPED    6

#define SIG_DFL  0
#define SIGINT   2
#define SIGKILL  9
#define SIGTSTP 20
#define SIGCONT 18

typedef struct {
    u64 rax, rbx, rcx, rdx;
    u64 rsi, rdi, rbp, rsp;
    u64 r8, r9, r10, r11, r12, r13, r14, r15;
    u64 rip, rflags;
    u64 cs, ss, ds, es, fs, gs;
} process_context_t;

typedef struct {
    u64 base;
    u64 length;
    u32 prot;
    u32 flags;
    u8 active;
    u8 lazy;
    u16 _pad;
} process_vm_region_t;

typedef struct {
    int pid;
    int ppid;
    char name[64];
    u32 state;
    u32 priority;
    process_context_t context;
    u8 *kernel_stack;
    u64 kernel_rsp;
    u64 user_entry;
    u64 user_rsp;
    u64 pml4;
    u64 sleep_until;
    int exit_code;
    bool in_use;
    bool is_user;
    bool is_foreground;
    int pending_signal;
    u64 brk;           
    u64 mmap_next;     
    process_vm_region_t vm_regions[PROCESS_MAX_VM_REGIONS];
    u32 uid;           
    u32 gid;           
    u32 euid;          
    u32 egid;          
    char cwd[VFS_MAX_PATH]; 
    struct vfs_file *files;  /* per-process file descriptor table
                                (VFS_MAX_OPEN entries, kernel heap) */
    u64 yield_rsp;   /* cooperative-block resume pointer (0 = not blocked):
                        points at the saved callee-saved + return-address
                        frame on this process's kernel stack. Appended at the
                        very end so the hardcoded asm offsets stay valid. */
} process_t;

#include <pinex/syscall.h>

typedef struct {
    u64 num;
    u64 arg1;
    u64 arg2;
    u64 arg3;
    u64 ret;
} syscall_regs_t;

void process_init(void);
int  process_create(const char *name, void (*entry)(void));
int  process_create_user(const char *name, u64 entry, u64 rsp, u64 pml4);
void process_exit(int code);
void process_sleep(u64 ms);
void schedule(void);
void process_yield(void);
void process_tick(void);
void process_wake_blocked(void);

process_t* process_get_current(void);
process_t* process_get_by_index(int index);
int process_count(void);
int process_get_current_index(void);
void process_set_current_index(int idx);
void process_reap(int pid);
void reap_walk_pml4(u64 pml4);
int process_resolve_user_page_fault(u64 addr, u64 error_code);

void switch_context(process_context_t *old, process_context_t *new);
void switch_to_user(u64 entry, u64 rsp, u64 pml4, u64 kernel_rsp);

process_t* process_find_slot(void);
u64 process_alloc_kernel_stack(void);
u64 process_kernel_stack_pages(void);
int process_alloc_pid(void);
int process_kill(int pid, int sig);
int process_find_pid(int pid);
void process_set_foreground(int pid);
int  process_get_foreground(void);
void process_signal_foreground(int sig);
void process_set_foreground_group(const int *pids, int count);
int process_is_foreground(int pid);
void process_clear_foreground_pid(int pid);

void syscall_handler(syscall_regs_t *regs);

u64 irq_tick_schedule(u64 *frame);
u64 schedule_exit(u64 *frame);

u64 process_build_next_frame(u64 *frame, process_t *next);
void process_block_switch(u64 *old_slot, process_t *next);
void resume_kernel_stub(void);

#endif
