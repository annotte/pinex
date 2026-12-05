#ifndef PINEX_PMP_SHA256_H
#define PINEX_PMP_SHA256_H

struct pmp_sha256_ctx {
    unsigned int state[8];
    unsigned long long bits;
    unsigned int used;
    unsigned char block[64];
};
static unsigned int pmp_rotr32(unsigned int x, unsigned int n) { return (x >> n) | (x << (32U-n)); }
static void pmp_sha256_transform(struct pmp_sha256_ctx *c, const unsigned char *b) {
    static const unsigned int k[64] = {
        0x428a2f98U,0x71374491U,0xb5c0fbcfU,0xe9b5dba5U,0x3956c25bU,0x59f111f1U,0x923f82a4U,0xab1c5ed5U,
        0xd807aa98U,0x12835b01U,0x243185beU,0x550c7dc3U,0x72be5d74U,0x80deb1feU,0x9bdc06a7U,0xc19bf174U,
        0xe49b69c1U,0xefbe4786U,0x0fc19dc6U,0x240ca1ccU,0x2de92c6fU,0x4a7484aaU,0x5cb0a9dcU,0x76f988daU,
        0x983e5152U,0xa831c66dU,0xb00327c8U,0xbf597fc7U,0xc6e00bf3U,0xd5a79147U,0x06ca6351U,0x14292967U,
        0x27b70a85U,0x2e1b2138U,0x4d2c6dfcU,0x53380d13U,0x650a7354U,0x766a0abbU,0x81c2c92eU,0x92722c85U,
        0xa2bfe8a1U,0xa81a664bU,0xc24b8b70U,0xc76c51a3U,0xd192e819U,0xd6990624U,0xf40e3585U,0x106aa070U,
        0x19a4c116U,0x1e376c08U,0x2748774cU,0x34b0bcb5U,0x391c0cb3U,0x4ed8aa4aU,0x5b9cca4fU,0x682e6ff3U,
        0x748f82eeU,0x78a5636fU,0x84c87814U,0x8cc70208U,0x90befffaU,0xa4506cebU,0xbef9a3f7U,0xc67178f2U
    };
    unsigned int w[64], a, bb, cc, d, e, f, g, h;
    unsigned int i;
    for (i = 0; i < 16; i++) w[i] = ((unsigned int)b[i*4] << 24) | ((unsigned int)b[i*4+1] << 16) | ((unsigned int)b[i*4+2] << 8) | b[i*4+3];
    for (i = 16; i < 64; i++) {
        unsigned int s0 = pmp_rotr32(w[i-15],7) ^ pmp_rotr32(w[i-15],18) ^ (w[i-15] >> 3);
        unsigned int s1 = pmp_rotr32(w[i-2],17) ^ pmp_rotr32(w[i-2],19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    a=c->state[0]; bb=c->state[1]; cc=c->state[2]; d=c->state[3]; e=c->state[4]; f=c->state[5]; g=c->state[6]; h=c->state[7];
    for (i = 0; i < 64; i++) {
        unsigned int s1 = pmp_rotr32(e,6) ^ pmp_rotr32(e,11) ^ pmp_rotr32(e,25);
        unsigned int ch = (e & f) ^ ((~e) & g);
        unsigned int t1 = h + s1 + ch + k[i] + w[i];
        unsigned int s0 = pmp_rotr32(a,2) ^ pmp_rotr32(a,13) ^ pmp_rotr32(a,22);
        unsigned int maj = (a & bb) ^ (a & cc) ^ (bb & cc);
        unsigned int t2 = s0 + maj;
        h=g; g=f; f=e; e=d+t1; d=cc; cc=bb; bb=a; a=t1+t2;
    }
    c->state[0]+=a; c->state[1]+=bb; c->state[2]+=cc; c->state[3]+=d;
    c->state[4]+=e; c->state[5]+=f; c->state[6]+=g; c->state[7]+=h;
}
static void pmp_sha256_init(struct pmp_sha256_ctx *c) {
    static const unsigned int init[8] = {0x6a09e667U,0xbb67ae85U,0x3c6ef372U,0xa54ff53aU,0x510e527fU,0x9b05688cU,0x1f83d9abU,0x5be0cd19U};
    memcpy(c->state, init, sizeof(init)); c->bits=0; c->used=0;
}
static void pmp_sha256_update(struct pmp_sha256_ctx *c, const unsigned char *p, unsigned long n) {
    while (n--) {
        c->block[c->used++] = *p++;
        if (c->used == 64) { pmp_sha256_transform(c, c->block); c->bits += 512ULL; c->used=0; }
    }
}
static void pmp_sha256_final(struct pmp_sha256_ctx *c, unsigned char out[32]) {
    unsigned int i = c->used;
    c->block[i++] = 0x80;
    if (i > 56) { while (i < 64) c->block[i++] = 0; pmp_sha256_transform(c, c->block); i=0; }
    while (i < 56) c->block[i++] = 0;
    c->bits += (unsigned long long)c->used * 8ULL;
    for (i = 0; i < 8; i++) c->block[63-i] = (unsigned char)(c->bits >> (i*8));
    pmp_sha256_transform(c, c->block);
    for (i = 0; i < 8; i++) { out[i*4]=(unsigned char)(c->state[i]>>24); out[i*4+1]=(unsigned char)(c->state[i]>>16); out[i*4+2]=(unsigned char)(c->state[i]>>8); out[i*4+3]=(unsigned char)c->state[i]; }
}

#endif
