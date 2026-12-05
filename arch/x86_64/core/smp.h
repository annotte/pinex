#ifndef SMP_H
#define SMP_H

#include <types.h>

#define MAX_CPUS 16

typedef struct {
    u64 stack_top;
    int cpu_id;
    u32 lapic_id;
    volatile int booted;
    volatile int alive;
} cpu_local_t;

extern cpu_local_t g_cpu_locals[MAX_CPUS];
extern int g_cpu_count;

int smp_get_cpu_id(void);
void smp_init(void);

#endif
