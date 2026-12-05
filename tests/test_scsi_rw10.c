#include "../arch/x86_64/drivers/usb/scsi_rw10.h"

static int expect_bytes(const unsigned char *actual,
                        const unsigned char *expected, unsigned long n) {
    for (unsigned long i = 0; i < n; ++i)
        if (actual[i] != expected[i]) return 0;
    return 1;
}

int main(void) {
    scsi_rw10_cdb_t cmd;
    static const unsigned char read_expected[10] = {
        0x28, 0x00, 0x12, 0x34, 0x56, 0x78, 0x00, 0x01, 0x2c, 0x00
    };
    static const unsigned char write_expected[10] = {
        0x2a, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x40, 0x00
    };

    scsi_rw10_init(&cmd, SCSI_CMD_READ10, 0x12345678u, 300u);
    if (!expect_bytes((const unsigned char *)&cmd, read_expected, 10)) return 1;

    scsi_rw10_init(&cmd, SCSI_CMD_WRITE10, 0x00000100u, 64u);
    if (!expect_bytes((const unsigned char *)&cmd, write_expected, 10)) return 2;

    return 0;
}
