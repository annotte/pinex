; Pinex - IRQ handlers (x86_64)
bits 64

extern timer_tick
extern kbd_handle_irq
extern isr_exception_handler
extern irq_tick_schedule
extern resume_from_frame
extern lapic_eoi
extern lapic_ok

global irq0_handler
global irq1_handler
global isr0
global isr6
global isr8
global isr13
global isr14
global spurious_handler

isr0:
    push 0          
    push 0          
    jmp isr_common

isr6:
    push 0          
    push 6          
    jmp isr_common

isr8:
    push 8
    jmp isr_common

isr13:
    push 13
    jmp isr_common

isr14:
    push 14
    jmp isr_common

isr_common:
    push rax
    push rbx
    push rcx
    push rdx
    push rbp
    push rdi
    push rsi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    cld
    mov rdi, [rsp + 120]
    mov rsi, [rsp + 128]
    lea rdx, [rsp + 136]
    call isr_exception_handler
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
    ; All exception stubs normalize the stack to [vector, error, RIP, CS, ...].
    ; Error-code exceptions get the error from the CPU; others push a dummy 0.
    ; Drop vector + error before iretq, otherwise it returns to vector/error as RIP/CS.
    add rsp, 16
    iretq

spurious_handler:
    iretq

irq0_handler:
    push rax
    push rbx
    push rcx
    push rdx
    push rbp
    push rdi
    push rsi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    cld

    ; Check if we came from user mode (CPL=3, CS = 0x1B)
    ; CS is at frame[16] = [rsp + 16*8]
    mov rax, [rsp + 128]
    test al, 3
    jnz .from_user

    ; Kernel mode: just timer tick, no context switch
    call timer_tick

.irq_done:
    mov al, 0x20
    out 0x20, al

    cmp byte [lapic_ok], 0
    je .no_apic_eoi0
    push rax
    call lapic_eoi
    pop rax
.no_apic_eoi0:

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

.from_user:
    ; User mode: timer tick + context switch
    mov rdi, rsp
    call irq_tick_schedule
    mov r15, rax          ; preserve resume value (r15 is callee-saved)

    mov al, 0x20
    out 0x20, al

    cmp byte [lapic_ok], 0
    je .no_apic_eoi0_u
    push rax
    call lapic_eoi
    pop rax
.no_apic_eoi0_u:

    mov rax, r15
    jmp resume_from_frame

irq1_handler:
    push rax
    push rbx
    push rcx
    push rdx
    push rbp
    push rdi
    push rsi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    cld

    call kbd_handle_irq
    mov al, 0x20
    out 0x20, al

    cmp byte [lapic_ok], 0
    je .no_apic_eoi1
    push rax
    call lapic_eoi
    pop rax
.no_apic_eoi1:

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

extern mouse_handle_irq
extern lapic_eoi          ; <--- ОБЯЗАТЕЛЬНО импортируй эту функцию из C
extern irq_dispatch

global irq12_handler
irq12_handler:
    push rax
    push rcx
    push rdx
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11

    call mouse_handle_irq

    ; PIC EOI (IRQ12 = slave PIC2): send to 0xA0 then 0x20, как в irq0/irq1.
    ; Без этого в PIC-fallback IRQ12 навсегда остаётся взведённым.
    mov al, 0x20
    out 0xA0, al
    mov al, 0x20
    out 0x20, al

    ; lapic_eoi сама проверяет lapic_ok
    call lapic_eoi

    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rax
    iretq

; ============ Generic device-IRQ stubs (AC97, etc.) ============
; Each stub pushes its IRQ number (0-15), then jumps to the shared path that
; calls irq_dispatch(irq), sends PIC + LAPIC EOI, and returns.
; These are used for vectors IRQ2-15 (except IRQ12 which has its own handler).

%macro GEN_IRQ 1
global generic_irq%1_handler
generic_irq%1_handler:
    push rax
    push rcx
    push rdx
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    cld
    mov edi, %1
    call irq_dispatch
    ; PIC EOI (slave first if >=8)
    %if %1 >= 8
    mov al, 0x20
    out 0xA0, al
    %endif
    mov al, 0x20
    out 0x20, al
    call lapic_eoi
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rax
    iretq
%endmacro

GEN_IRQ 2
GEN_IRQ 3
GEN_IRQ 4
GEN_IRQ 5
GEN_IRQ 6
GEN_IRQ 7
GEN_IRQ 8
GEN_IRQ 9
GEN_IRQ 10
GEN_IRQ 11
GEN_IRQ 13
GEN_IRQ 14
GEN_IRQ 15
