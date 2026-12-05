
.global _start

_start:
    bl kernel_main
1:  wfi
    b 1b