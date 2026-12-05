

static const char msg[] = "Hello from ring 3!\n";

void _start(void) {
    __asm__ volatile(
        "mov $3, %%rax\n"
        "mov $1, %%rdi\n"
        "lea %0, %%rsi\n"
        "mov $20, %%rdx\n"
        "int $0x80\n"
        :
        : "m"(msg)
        : "rax", "rdi", "rsi", "rdx", "memory"
    );

    __asm__ volatile(
        "mov $0, %%rax\n"
        "mov $42, %%rdi\n"
        "int $0x80\n"
        :
        :
        : "rax", "rdi"
    );

    for (;;) __asm__ volatile("hlt");
}
