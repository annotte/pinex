#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/mman.h>

/* Guest-side Stage 8 regression for demand paging and fork COW. */
/* Guest-side Stage 8 regression for lazy anonymous mappings and fork COW. */
static int vmtest_main(long argc, char **argv) {
    (void)argc;
    (void)argv;

    /* Two pages become resident before fork; the third remains lazy. */
    const unsigned long length = 3UL * 4096UL;
    volatile int *mem = (volatile int*)mmap(
        0, length, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    if (mem == MAP_FAILED) {
        printf("vmtest: FAIL: mmap returned MAP_FAILED\n");
        return 1;
    }

    /* Read-first on page 0 and write-first on page 1 must both zero-fill. */
    if (mem[0] != 0 || mem[1024] != 0) {
        printf("vmtest: FAIL: anonymous pages are not zero-filled\n");
        munmap((void*)mem, length);
        return 1;
    }
    mem[0] = 42;
    mem[1024] = 7;

    int child = fork();
    if (child < 0) {
        printf("vmtest: FAIL: fork failed\n");
        munmap((void*)mem, length);
        return 1;
    }

    if (child == 0) {
        if (mem[0] != 42 || mem[1024] != 7) {
            printf("vmtest: FAIL: child initial memory differs\n");
            exit(2);
        }

        /* This page was not resident at fork.  The child must inherit only
           the region metadata and instantiate its own zero-filled page. */
        if (mem[2048] != 0) {
            printf("vmtest: FAIL: inherited lazy page is not zero-filled\n");
            exit(3);
        }
        mem[2048] = 21;

        mem[0] = 99;
        mem[1024] = 11;
        if (mem[0] != 99 || mem[1024] != 11 || mem[2048] != 21) {
            printf("vmtest: FAIL: child COW/lazy writes did not stick\n");
            exit(4);
        }
        printf("vmtest: child COW writes: 99, 11; lazy write: 21\n");
        exit(0);
    }

    int reaped = 0;
    for (int tries = 0; tries < 500; tries++) {
        int r = waitpid(child, 0, 0);
        if (r == child) {
            reaped = 1;
            break;
        }
        if (r < 0) {
            printf("vmtest: FAIL: waitpid failed\n");
            munmap((void*)mem, length);
            return 1;
        }
        sleep(10);
    }

    if (!reaped) {
        printf("vmtest: FAIL: child did not exit\n");
        munmap((void*)mem, length);
        return 1;
    }

    if (mem[0] != 42 || mem[1024] != 7) {
        printf("vmtest: FAIL: child writes changed parent COW pages (%d, %d)\n",
               mem[0], mem[1024]);
        munmap((void*)mem, length);
        return 1;
    }
    /* After the child exits, the parent's sole reference should be promoted
       in place on write rather than copied again. */
    mem[0] = 43;
    if (mem[0] != 43) {
        printf("vmtest: FAIL: single-reference COW promotion failed\n");
        munmap((void*)mem, length);
        return 1;
    }
    /* The parent independently faults its still-lazy third page after wait. */
    if (mem[2048] != 0) {
        printf("vmtest: FAIL: child lazy-page write leaked into parent (%d)\n",
               mem[2048]);
        munmap((void*)mem, length);
        return 1;
    }

    if (munmap((void*)mem, length) < 0) {
        printf("vmtest: FAIL: munmap failed\n");
        return 1;
    }

    printf("vmtest: PASS: lazy zero-fill, inherited lazy mapping, fork COW isolation\n");
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call vmtest_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}
