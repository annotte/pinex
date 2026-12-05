#include <stdio.h>
#include <unistd.h>

int main(void) {
    printf("Hello from dynamic Pinex!\n");
    printf("dynamic libc pid=%d\n", getpid());
    return 0;
}
