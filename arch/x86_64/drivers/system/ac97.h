#ifndef AC97_H
#define AC97_H

#include <types.h>

/* Mixer (NACM) registers (16-bit). */
#define AC97_MIX_RESET    0x00
#define AC97_MIX_MASTER   0x02   /* Master volume + mute */
#define AC97_MIX_PCMOUT   0x18   /* PCM out volume + mute */
#define AC97_EXT_AUDIO_CTRL 0x2A /* Extended audio control (VRA bit) */
#define AC97_MIX_PCMRATE  0x2C   /* PCM front DAC rate */
#define AC97_MIX_RESETCTRL 0x7A  /* D3 / reset control */

/* AC97 native bus mastering (NABM, BAR1) — PCM-out bus master at 0x10.
   Matches the Intel ICH / QEMU AC97 register map. */
#define AC97_NA_PO_BDBAR  0x10   /* PCM Out buffer descriptor base (32-bit) */
#define AC97_NA_PO_CIV    0x14   /* Current index */
#define AC97_NA_PO_LVI    0x15   /* Last valid index */
#define AC97_NA_PO_SR     0x16   /* Status (16-bit) */
#define AC97_NA_PO_PICB   0x18   /* Position in current buffer */
#define AC97_NA_PO_PIV    0x1A   /* Prefetched index */
#define AC97_NA_PO_CR     0x1B   /* Control */

/* PCM-out control bits (CR). */
#define AC97_PO_CR_RPBM   0x01   /* Run/pause bus master (1 = run) */
#define AC97_PO_CR_RR     0x02   /* Reset bus master */
#define AC97_PO_CR_LVBIE  0x04   /* Last valid buffer interrupt enable */
#define AC97_PO_CR_FEIE   0x08   /* FIFO error interrupt enable */
#define AC97_PO_CR_IOCE   0x10   /* Interrupt on completion enable */

/* PCM-out status bits (SR). */
#define AC97_PO_SR_DCH    0x01   /* DMA controller halted */
#define AC97_PO_SR_CELV   0x02   /* Current equals last valid */
#define AC97_PO_SR_LVBCI  0x04   /* Last valid buffer completion */
#define AC97_PO_SR_BCIS   0x08   /* Buffer completion interrupt status */

/* BDL entry flags (in the high word of the second dword). */
#define AC97_BD_IOC       (1u << 31)   /* interrupt on completion */
#define AC97_BD_BUP       (1u << 30)   /* back up / repeat last */

/* Extended Audio Control/Status (0x2A): variable-rate audio. */
#define EACS_VRA          0x0001
#define EACS_VRM          0x0002

/* 24-entry buffer descriptor list, 8 bytes per entry. */
#define AC97_MAX_BUFS 16
/* One 4 KiB DMA buffer => max 1024 stereo-16 frames, no overflow. */
#define AC97_BUF_SAMPLES 1024

int ac97_init(void);
int ac97_available(void);
/* Play a stereo 16-bit little-endian PCM buffer (bytes) through AC97.
   Blocks (polls) until the whole buffer has been consumed. */
int ac97_play_pcm(const void *data, u32 bytes, int rate);

/* Play a simple square-wave tone at `freq` Hz for `ms` milliseconds. */
int ac97_play_tone(int freq, int ms);

/* Anything with a valid PCI multimedia/audio device. */
int ac97_probe(void);

#endif
