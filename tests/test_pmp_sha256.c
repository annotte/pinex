#include <stdio.h>
#include <string.h>
#include "../userspace/bin/pmp_sha256.h"

static int hash(const char *in, char out[65]) {
    static const char digits[] = "0123456789abcdef";
    struct pmp_sha256_ctx c;
    unsigned char digest[32];
    unsigned int i;
    pmp_sha256_init(&c);
    pmp_sha256_update(&c, (const unsigned char *)in, (unsigned long)strlen(in));
    pmp_sha256_final(&c, digest);
    for (i = 0; i < 32; i++) { out[i*2] = digits[digest[i] >> 4]; out[i*2+1] = digits[digest[i] & 15]; }
    out[64] = '\0';
    return 0;
}
int main(void) {
    char out[65];
    hash("abc", out);
    if (strcmp(out, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") != 0) {
        fprintf(stderr, "SHA-256 regression failed: %s\n", out); return 1;
    }
    hash("", out);
    if (strcmp(out, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") != 0) {
        fprintf(stderr, "SHA-256 empty-string regression failed: %s\n", out); return 1;
    }
    puts("pmp SHA-256 regression: PASS");
    return 0;
}
