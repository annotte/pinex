; Pinex — Context switching (x86_64)
bits 64

global switch_context
global switch_to_user
global syscall_entry
global g_resume_rsp
global process_block_switch
global resume_kernel_stub
global resume_from_frame

extern syscall_dispatch_frame
extern process_get_current
extern schedule_exit
extern gdt_set_tss_rsp0
extern process_build_next_frame

; process_t layout offsets:
; int pid(4) + int ppid(4) + char name[64](64) = 72 bytes before state
PROC_STATE_OFFSET equ 72
; is_foreground: after state(4)+priority(4)+context(192)+kernel_stack(8)+
;   kernel_rsp(8)+user_entry(8)+user_rsp(8)+pml4(8)+sleep_until(8)+exit_code(4)+
;   in_use(1)+is_user(1) = 72+4+4+192+8+8+8+8+8+8+4+1+1 = 326
PROC_FOREGROUND_OFFSET equ 326
PROC_ZOMBIE equ 4

section .data
align 8
g_resume_rsp: dq 0

section .text

; switch_context(process_context_t *old, process_context_t *new)
switch_context:
    mov [rdi + 8],   rbx
    mov [rdi + 48],  rbp
    mov [rdi + 56],  rsp
    mov [rdi + 96],  r12
    mov [rdi + 104], r13
    mov [rdi + 112], r14
    mov [rdi + 120], r15
    mov rax, [rsp]
    mov [rdi + 128], rax

    mov rbx,  [rsi + 8]
    mov rbp,  [rsi + 48]
    mov rsp,  [rsi + 56]
    mov r12,  [rsi + 96]
    mov r13,  [rsi + 104]
    mov r14,  [rsi + 112]
    mov r15,  [rsi + 120]
    push qword [rsi + 128]
    ret

; kernel-stub resume: process was blocked mid-syscall; the saved callee-saved
; regs are on rsp (yield_rsp). Pop them and ret into the blocked continuation.
resume_kernel_stub:
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    ret

; rax = process_build_next_frame() result:
;   - even value: base of a timer-format iretq frame (pop 15 GPRs, iretq).
;   - odd value : the low bit tags a kernel-stack resume; (rax-1) = yield_rsp
;                 (an lret to ring0 would not restore RSP across the iretq).
resume_from_frame:
    test rax, 1
    jnz .rf_kernel
    mov rsp, rax
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rsi
    pop rdi
    pop rbp
    pop rdx
    pop rcx
    pop rbx
    pop rax
    iretq
.rf_kernel:
    and rax, ~1
    mov rsp, rax
    jmp resume_kernel_stub

; cooperative block switch
; void process_block_switch(u64 *old_slot, process_t *next)
; Save this process's kernel continuation, then reserve a private 160-byte
; iret frame BELOW it.  The frame is relative to the current rsp, avoiding
; corruption of live kernel frames caused by a fixed kernel_rsp-160 address.
process_block_switch:
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15
    lea rax, [rsp]
    mov [rdi], rax            ; *old_slot = saved resume rsp (points at rbx)

    ; The saved continuation remains above this storage.  Reserve 20 qwords
    ; for the r15..rax + iret frame used by resume_from_frame.
    sub rsp, 160
    mov rdi, rsp              ; arg1 = frame storage
    ; rsi already contains next process
    call process_build_next_frame
    jmp resume_from_frame

; switch_to_user(entry, user_rsp, pml4, kernel_rsp) — enter user mode
switch_to_user:
    mov [rel g_resume_rsp], rsp

    mov rax, rdx
    mov cr3, rax

    mov rsp, rcx
    push 0x23
    push rsi
    pushfq
    pop rax
    or rax, 0x200
    push rax
    push 0x1B
    push rdi

    mov ax, 0x23
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    xor rax, rax
    xor rcx, rcx
    xor rdx, rdx
    xor rsi, rsi
    xor rdi, rdi
    xor r8, r8
    xor r9, r9
    xor r10, r10
    xor r11, r11
    iretq

; int 0x80 syscall entry
syscall_entry:
    push r15
    push r14
    push r13
    push r12
    push r11
    push r10
    push r9
    push r8
    push rbp
    push rdi
    push rsi
    push rdx
    push rcx
    push rbx
    push rax

    ; Call syscall handler with full frame pointer
    mov rdi, rsp
    call syscall_dispatch_frame

    mov [rsp], rax

    call process_get_current
    test rax, rax
    jz .normal
    cmp dword [rax + PROC_STATE_OFFSET], PROC_ZOMBIE
    je .exit

.normal:
.normal_restore:
    pop rax
    pop rbx
    pop rcx
    pop rdx
    pop rsi
    pop rdi
    pop rbp
    pop r8
    pop r9
    pop r10
    pop r11
    pop r12
    pop r13
    pop r14
    pop r15
    iretq

.exit:
    ; Check if process is foreground — if so, return to cmd_run
    call process_get_current
    test rax, rax
    jz .schedule_next_proc
    cmp byte [rax + PROC_FOREGROUND_OFFSET], 0
    jne .foreground_exit

.schedule_next_proc:
    ; Background or kernel process: find next ready process
    mov rdi, rsp
    call schedule_exit
    test rax, rax
    jz .exit_halt
    jmp resume_from_frame

.foreground_exit:
    mov rsp, [rel g_resume_rsp]
    ; Restore kernel's TSS RSP0 (user process stack was just freed)
    mov rdi, rsp
    call gdt_set_tss_rsp0
    ; int 0x80 is an interrupt gate -> cleared IF; re-enable it
    sti
    ret

.exit_halt:
    cli
.hlt_loop:
    hlt
    jmp .hlt_loop
