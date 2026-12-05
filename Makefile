.PHONY: all run run-bios run-net run-net-bios run-fat32 run-fat32-usb fat32-test-image debug info clean check-deps toolchain gcc-binutils rootfs userspace-abi host-tests

ENABLE_TOOLCHAIN ?= 0
NET_QEMU ?= 0
KCC ?= x86_64-elf-gcc
KLD ?= x86_64-elf-ld
KAS  = nasm
OBJCOPY ?= objcopy
CC = x86_64-linux-gnu-gcc
LD = ld

ifeq ($(shell command -v $(KCC) 2>/dev/null),)
    KCC = x86_64-linux-gnu-gcc
    KLD = ld
    $(warning "x86_64-elf-gcc not found, using $(KCC)")
endif

OVMF_PATHS := \
    /usr/share/edk2/x64/OVMF.4m.fd \
    /usr/share/ovmf/OVMF.fd \
    /usr/share/OVMF/OVMF.fd \
    /usr/share/edk2/ovmf/OVMF_CODE.fd \
    /usr/share/qemu/OVMF.fd

OVMF ?= $(firstword $(wildcard $(OVMF_PATHS)))

KCFLAGS = \
    -m64 \
    -std=c11 \
    -O2 \
    -Wall \
    -Wextra \
    -Wno-override-init \
    -ffreestanding \
    -fno-stack-protector \
    -fno-pic \
    -mcmodel=large \
    -mno-red-zone \
    -mno-mmx \
    -mno-sse \
    -mno-sse2 \
    -I. \
    -Iinclude \
    -Ikernel/core \
    -Ikernel/dev \
    -Ikernel/fs \
    -Ikernel/shell \
    -Ikernel/drivers/video \
    -Ikernel/font \
    -Iarch/x86_64/core \
    -Iarch/x86_64/boot \
    -Iarch/x86_64/drivers/video \
    -Iarch/x86_64/drivers/input \
    -Iarch/x86_64/drivers/system \
    -Iarch/x86_64/drivers/usb \
    -Iarch/x86_64/drivers/net \
    -Ikernel/net \
    -Iuserspace/gui \
    -Ilimine \
    -ffunction-sections \
    -fdata-sections \
	-finput-charset=UTF-8

# QEMU slirp (user) network layout: guest 10.0.2.15/24, gateway 10.0.2.2.
# Set NET_QEMU=1 to build the kernel with that static IP (used by run-net).
ifeq ($(NET_QEMU),1)
KCFLAGS += -DNET_IP_DEFAULT=0x0A00020F -DNET_MASK_DEFAULT=0xFFFFFF00 -DNET_GW_DEFAULT=0x0A000202 -DNET_DNS_DEFAULT=0x0A000203
endif

# USB_DEBUG=1 adds verbose COM1 tracing in the USB stack (xhci/usb_core/msd).
ifeq ($(USB_DEBUG),1)
KCFLAGS += -DUSB_DEBUG
endif

# DHCP_DEBUG=1 adds COM1 tracing in the DHCP client (kernel/net/dhcp.c).
ifeq ($(DHCP_DEBUG),1)
KCFLAGS += -DDH
endif

# SMP_DEBUG=1 adds COM1 tracing of AP bring-up status (arch/x86_64/core/smp.c).
ifeq ($(SMP_DEBUG),1)
KCFLAGS += -DSMP_DEBUG
endif

KLDFLAGS = --no-dynamic-linker -z max-page-size=0x1000 -gc-sections
ISO_IMAGE   = pinex.iso
ISO_DIR     = iso
LIMINE_DIR  = limine

KERN_OBJS = \
    kernel/core/kernel.o \
    kernel/core/panic.o \
    kernel/core/mm.o \
    kernel/core/process.o \
    kernel/core/syscall.o \
    kernel/core/user_copy.o \
    kernel/core/elf.o \
    kernel/core/initrd.o \
    kernel/core/users.o \
	kernel/fs/fb_dev.o \
    arch/x86_64/core/paging.o \
    arch/x86_64/core/gdt.o \
    arch/x86_64/core/switch_context.o \
    arch/x86_64/core/interrupt_handlers.o \
    arch/x86_64/core/interrupts.o \
    arch/x86_64/core/ioapic.o \
    arch/x86_64/core/lapic.o \
    arch/x86_64/core/irq.o \
    arch/x86_64/core/smp.o \
    arch/x86_64/boot/boot.o \
    arch/x86_64/boot/boot_limine.o \
    arch/x86_64/drivers/video/vga.o \
    arch/x86_64/drivers/input/keyboard.o \
    arch/x86_64/drivers/input/mouse.o \
    arch/x86_64/drivers/system/timer.o \
    arch/x86_64/drivers/system/rtc.o \
    arch/x86_64/drivers/system/block.o \
    arch/x86_64/drivers/system/pci.o \
    arch/x86_64/drivers/system/ahci.o \
    arch/x86_64/drivers/system/ac97.o \
    arch/x86_64/drivers/net/e1000.o \
    kernel/net/net.o \
    kernel/net/arp.o \
    kernel/net/ip.o \
    kernel/net/udp.o \
    kernel/net/tcp.o \
    kernel/net/dns.o \
    kernel/net/dhcp.o \
    arch/x86_64/drivers/usb/usb_core.o \
    arch/x86_64/drivers/usb/uhci.o \
    arch/x86_64/drivers/usb/ehci.o \
    arch/x86_64/drivers/usb/xhci.o \
    arch/x86_64/drivers/usb/usb_msd.o \
    arch/x86_64/drivers/usb/usb_mouse.o \
	arch/x86_64/drivers/input/input.o \
    kernel/drivers/video/bmp.o \
    kernel/font/font_data.o \
    kernel/fs/vfs.o \
    kernel/fs/tty_dev.o \
    kernel/fs/ext2.o \
    kernel/fs/fat32.o \
    kernel/fs/iso9660.o \
    kernel/dev/device_manager.o \
    arch/x86_64/drivers/system/partition.o \


BOOT_OBJ  = arch/x86_64/boot/kernel_entry.o
# Objects that must NOT go into the Limine build (lower-half .mb2/.boot32
# sections / multiboot2 backend) — Limine rejects lower-half PT_LOADs.
KERN_GRUB_OBJS = arch/x86_64/boot/boot32.o arch/x86_64/boot/boot_multiboot2.o
ALL_OBJS  = $(BOOT_OBJ) $(KERN_OBJS) $(KERN_GRUB_OBJS)

# process.h changes the process_t layout (including lazy VM-region metadata).
# Keep every translation unit that dereferences process_t in sync; this Makefile
# intentionally avoids generated .d files for the freestanding kernel.
kernel/core/kernel.o kernel/core/process.o kernel/core/user_copy.o kernel/core/users.o kernel/core/syscall.o kernel/fs/vfs.o kernel/fs/fb_dev.o kernel/net/tcp.o arch/x86_64/drivers/system/timer.o: kernel/core/process.h

# vfs.h changes the concrete inode layout.  Keep the legacy Makefile (which
# does not generate compiler dependency files) from reusing stale objects.
kernel/core/kernel.o kernel/core/process.o kernel/core/elf.o kernel/core/initrd.o kernel/core/users.o kernel/core/syscall.o kernel/fs/vfs.o kernel/fs/tty_dev.o kernel/fs/fb_dev.o kernel/fs/ext2.o kernel/fs/fat32.o kernel/fs/iso9660.o kernel/dev/device_manager.o: kernel/fs/vfs.h
kernel/fs/ext2.o: kernel/fs/ext2.h arch/x86_64/drivers/system/block.h
arch/x86_64/drivers/system/block.o arch/x86_64/drivers/system/partition.o: arch/x86_64/drivers/system/block.h
arch/x86_64/drivers/usb/usb_msd.o: arch/x86_64/drivers/usb/scsi_rw10.h arch/x86_64/drivers/usb/uhci.h arch/x86_64/drivers/system/block.h
arch/x86_64/drivers/usb/xhci.o: arch/x86_64/drivers/usb/xhci.h arch/x86_64/drivers/usb/usb_hci.h
arch/x86_64/drivers/usb/usb_core.o: arch/x86_64/drivers/usb/usb_hci.h arch/x86_64/drivers/usb/uhci.h arch/x86_64/drivers/usb/ehci.h arch/x86_64/drivers/usb/xhci.h
arch/x86_64/drivers/system/ahci.o arch/x86_64/drivers/system/partition.o: arch/x86_64/drivers/system/block.h

GRUB_ISO      = pinex-grub.iso
GRUB_ISO_DIR  = grub-iso
ROOTFS_IMAGE = pinex-root-v2.img
FAT32_TEST_IMAGE = pinex-fat32-test.img
ROOTFS_TOOL = tools/mkrootfs.py

all: check-deps $(if $(filter 1,$(ENABLE_TOOLCHAIN)),toolchain) $(ISO_IMAGE) $(GRUB_ISO) $(ROOTFS_IMAGE) rootfs-check

HOSTCC ?= gcc
HOST_TEST_DIR = .host-tests

host-tests:
	@rm -rf $(HOST_TEST_DIR)
	@mkdir -p $(HOST_TEST_DIR)
	@echo "[HOST-TEST] initrd population uses a writable VFS descriptor"
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -I. -Iinclude -Ikernel/core -Ikernel/fs \
		-o $(HOST_TEST_DIR)/test_initrd_write tests/test_initrd_write.c
	@$(HOST_TEST_DIR)/test_initrd_write
	@echo "[HOST-TEST] cat stdin semantics"
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -fno-builtin -ffunction-sections -fdata-sections \
		-I. -Iinclude -Itoolchain/libpinex -Itoolchain/headers -Itoolchain/headers/pinex \
		-Wl,--gc-sections -o $(HOST_TEST_DIR)/test_cat_semantics tests/test_cat_semantics.c
	@$(HOST_TEST_DIR)/test_cat_semantics
	@echo "[HOST-TEST] sleep timing"
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -ffunction-sections -fdata-sections \
		-I. -Iinclude -Ikernel/core -Ikernel/fs -Ikernel/net \
		-Iarch/x86_64/core -Iarch/x86_64/boot -Iarch/x86_64/drivers/system -Iarch/x86_64/drivers/video \
		-Wl,--gc-sections -o $(HOST_TEST_DIR)/test_sleep tests/test_sleep.c
	@$(HOST_TEST_DIR)/test_sleep
	@echo "[HOST-TEST] acsh parser"
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -ffunction-sections -fdata-sections \
		-I. -Iinclude -Itoolchain/libpinex -Itoolchain/headers -Itoolchain/headers/pinex \
		-Wl,--gc-sections -o $(HOST_TEST_DIR)/test_acsh_parser tests/test_acsh_parser.c
	@$(HOST_TEST_DIR)/test_acsh_parser
	@echo "[HOST-TEST] TCP state machine"
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -fno-builtin \
		-I. -Iinclude -Ikernel/core -Ikernel/fs -Ikernel/net \
		-Iarch/x86_64/drivers/system -Iarch/x86_64/boot \
		-o $(HOST_TEST_DIR)/test_tcp_unit tests/test_tcp_unit.c
	@$(HOST_TEST_DIR)/test_tcp_unit
	@echo "[HOST-TEST] process groups"
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -ffunction-sections -fdata-sections \
		-I. -Iinclude -Ikernel/core -Ikernel/fs -Ikernel/net \
		-Iarch/x86_64/core -Iarch/x86_64/boot -Iarch/x86_64/drivers/system -Iarch/x86_64/drivers/video \
		-Wl,--gc-sections -o $(HOST_TEST_DIR)/test_process_groups tests/test_process_groups.c
	@$(HOST_TEST_DIR)/test_process_groups
	@echo "[HOST-TEST] PMP resolver core"
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -I. -o $(HOST_TEST_DIR)/test_pmp_core tests/test_pmp_core.c
	@$(HOST_TEST_DIR)/test_pmp_core
	@echo "[HOST-TEST] PMP SHA-256"
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -I. -o $(HOST_TEST_DIR)/test_pmp_sha256 tests/test_pmp_sha256.c
	@$(HOST_TEST_DIR)/test_pmp_sha256
	@echo "[HOST-TEST] PMP remote client guards"
	@python3 tests/test_pmp_remote_source.py
	@echo "[HOST-TEST] PMP repository generator"
	@python3 tests/test_mkrepo.py
	@echo "[HOST-TEST] VFS O_APPEND behavior guard"
	@python3 tests/test_vfs_append_source.py
	@echo "[HOST-TEST] TCC sysroot search paths"
	@python3 tests/test_tcc_sysroot_paths.py
	@echo "[HOST-TEST] physical page references (COW accounting)"
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -ffunction-sections -fdata-sections -I. -Iinclude -Ikernel/core -Iarch/x86_64/core -Iarch/x86_64/boot -Iarch/x86_64/drivers/video -Iarch/x86_64/drivers/system -Wl,--gc-sections -o $(HOST_TEST_DIR)/test_phys_refcount tests/test_phys_refcount.c
	@$(HOST_TEST_DIR)/test_phys_refcount
	@echo "[HOST-TEST] SCSI READ10/WRITE10 CDB encoding"
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -Iinclude -o $(HOST_TEST_DIR)/test_scsi_rw10 tests/test_scsi_rw10.c
	@$(HOST_TEST_DIR)/test_scsi_rw10
	@echo "SCSI READ10/WRITE10 CDB regression: PASS"
	@echo "[HOST-TEST] persistent block write/flush source wiring"
	@python3 tests/test_storage_write_source.py
	@echo "[HOST-TEST] PCI bus enumeration bounds and controller scan capacity"
	@python3 tests/test_pci_scan_source.py
	@echo "[HOST-TEST] AHCI bring-up diagnostics and legacy LBA support"
	@python3 tests/test_ahci_init_source.py
	@echo "[HOST-TEST] storage management utilities and mount lifecycle"
	@python3 tests/test_storage_management.py
	@echo "[HOST-TEST] COW/demand-paging source wiring"
	@python3 tests/test_vm_source.py
	@echo "[HOST-TEST] syscall6 argument extraction"
	@python3 tests/test_syscall_frame_args.py
	@echo "[HOST-TEST] x86_64 ISR exception return frame"
	@python3 tests/test_isr_return_frame.py
	@echo "[HOST-TEST] Pinex ext2 persistent writes"
	@python3 tests/test_ext2_write.py
	@echo "[HOST-TEST] FAT32/VFAT persistent writes"
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -D_PINEX_SIZE_T -include stddef.h -Iinclude -Ikernel/fs -Iarch/x86_64/drivers/system -Iarch/x86_64/drivers/video -Iarch/x86_64/boot tests/test_fat32_write.c kernel/fs/fat32.c -o $(HOST_TEST_DIR)/test_fat32_write
	@$(HOST_TEST_DIR)/test_fat32_write
	@rm -rf $(HOST_TEST_DIR)

# Generate a small-but-valid FAT32 volume populated by the FAT32/VFAT host test.
# It can be attached as an AHCI disk (run-fat32) or an emulated USB flash drive
# (run-fat32-usb). The image is disposable test data, not the Pinex root disk.
fat32-test-image:
	@rm -rf $(HOST_TEST_DIR)
	@mkdir -p $(HOST_TEST_DIR)
	@$(HOSTCC) -std=c11 -O2 -Wall -Wextra -D_PINEX_SIZE_T -include stddef.h \
		-Iinclude -Ikernel/fs -Iarch/x86_64/drivers/system -Iarch/x86_64/drivers/video -Iarch/x86_64/boot \
		tests/test_fat32_write.c kernel/fs/fat32.c -o $(HOST_TEST_DIR)/test_fat32_write
	@$(HOST_TEST_DIR)/test_fat32_write $(FAT32_TEST_IMAGE)
	@rm -rf $(HOST_TEST_DIR)
	@echo "[FAT32] Test volume ready: $(FAT32_TEST_IMAGE)"

run-fat32: $(ISO_IMAGE) $(ROOTFS_IMAGE) fat32-test-image rootfs-check
	@if [ -z "$(OVMF)" ]; then echo "[!] OVMF not found."; exit 1; fi
	@echo "[QEMU] FAT32 test disk attached as the second AHCI disk (hdb)"
	@qemu-system-x86_64 -bios $(OVMF) -cdrom $(ISO_IMAGE) -m 2048 -no-reboot -no-shutdown \
		-serial stdio -vga std -device ich9-ahci,id=ahci \
		-drive file=$(ROOTFS_IMAGE),format=raw,if=none,id=rootdisk \
		-device ide-hd,drive=rootdisk,bus=ahci.0 \
		-drive file=$(FAT32_TEST_IMAGE),format=raw,if=none,id=fatdisk \
		-device ide-hd,drive=fatdisk,bus=ahci.1

# USB-specific object list. run-fat32-usb forces these to rebuild with COM1
# tracing so the boot log exposes PCI BAR/MMIO and enumeration failures.
USB_DRIVER_OBJS = arch/x86_64/drivers/usb/usb_core.o \
	arch/x86_64/drivers/usb/usb_msd.o \
	arch/x86_64/drivers/usb/xhci.o

run-fat32-usb: $(ROOTFS_IMAGE) fat32-test-image rootfs-check
	@if [ -z "$(OVMF)" ]; then echo "[!] OVMF not found."; exit 1; fi
	@rm -f $(USB_DRIVER_OBJS) kernel.bin $(ISO_IMAGE)
	$(MAKE) $(ISO_IMAGE) USB_DEBUG=1
	@echo "[QEMU] FAT32 test image emulated as a USB Mass Storage flash drive"
	@qemu-system-x86_64 -bios $(OVMF) -cdrom $(ISO_IMAGE) -m 2048 -no-reboot -no-shutdown \
		-serial stdio -vga std -device ich9-ahci,id=ahci \
		-drive file=$(ROOTFS_IMAGE),format=raw,if=none,id=rootdisk \
		-device ide-hd,drive=rootdisk,bus=ahci.0 \
		-device qemu-xhci,id=xhci \
		-drive file=$(FAT32_TEST_IMAGE),format=raw,if=none,id=usbdisk \
		-device usb-storage,bus=xhci.0,drive=usbdisk


check-deps:

$(LIMINE_DIR):
	@echo "[LIMINE] Downloading latest stable version..."
	@mkdir -p $(LIMINE_DIR)
	@git clone https://github.com/limine-bootloader/limine.git $(LIMINE_DIR) --branch=v8.x-binary --depth=1 || \
	{ echo "Failed to download Limine. Check internet connection."; exit 1; }
	@echo "[LIMINE] Installed to ./$(LIMINE_DIR)"
	@echo "[LIMINE] Building limine utility (linux)..." 
	@$(MAKE) -C $(LIMINE_DIR) limine

# ---- Limine build (higher-half only, no lower-half PHDRs) ----
kernel.bin: $(BOOT_OBJ) $(KERN_OBJS) arch/x86_64/kernel-limine.ld $(LIMINE_DIR)
	@echo "[LD] $@"
	@$(KLD) -T arch/x86_64/kernel-limine.ld $(KLDFLAGS) -o $@ $(BOOT_OBJ) $(KERN_OBJS) || { echo "Linking error"; exit 1; }
	@echo "[LD] OK, size: $$(wc -c < $@) bytes"

# ---- GRUB (multiboot2) build: 32-bit stub at 0x100000 + kernel higher half ----
kernel-grub.bin: $(BOOT_OBJ) $(KERN_OBJS) $(KERN_GRUB_OBJS) arch/x86_64/kernel-grub.ld $(LIMINE_DIR)
	@echo "[LD] $@"
	@$(KLD) -T arch/x86_64/kernel-grub.ld $(KLDFLAGS) -o $@ $(BOOT_OBJ) $(KERN_OBJS) $(KERN_GRUB_OBJS) || { echo "Linking error"; exit 1; }
	@echo "[LD] OK, size: $$(wc -c < $@) bytes"

tools/hello.elf: tools/hello_nasm.s tools/hello.ld
	@echo "[AS] tools/hello_nasm.s"
	@nasm -f elf64 tools/hello_nasm.s -o tools/hello_nasm.o
	@echo "[LD] $@"
	@ld -o $@ -m elf_x86_64 -Ttext=0x400000 -e _start --no-dynamic-linker \
	-z max-page-size=0x1 -N -s tools/hello_nasm.o 2>&1 || \
	echo "[WARN] Failed to build $@"

# Userspace binaries are declared before INITRD/ROOTFS dependencies so GNU make
# sees the complete dependency graph during parsing.
USR_BINS := ls clear reboot poweroff uname acsh test abi_test dyn_test gui gterm hold touch mkdir edit ps cat sudo passwd chmod chown whoami ping kill rm rmdir fetch cp beep pmp tcpget vmtest sync mount umount blkid
USR_BIN_TARGETS = $(addprefix sysroot/bin/,$(USR_BINS))
USR_BIN_HEADERS = $(addprefix include/,$(addsuffix _elf.h,$(USR_BINS)))

INITRD = pinex.initrd
INITRD_TOOL = tools/mkinitrd.py
INITRD_TARGETS = $(USR_BIN_TARGETS) sysroot/sbin/init sysroot/bin/tcc sysroot/usr/lib/libc.a sysroot/lib/libc.a sysroot/lib/libpinex.so sysroot/lib/ld.so sysroot/lib/libtcc1.a sysroot/bin/runmain.o sysroot/bin/crt1.o sysroot/bin/crti.o sysroot/bin/crtn.o

$(INITRD): $(INITRD_TOOL) $(USR_BIN_TARGETS) $(INITRD_TARGETS) userspace/hello.c userspace/gui/cursor.bmp $(shell find userspace/tcc/tcc_includes -type f 2>/dev/null) userspace/tcc/tccdefs.h
	@echo "[INITRD] Building $@"
	@python3 $(INITRD_TOOL) $@ sysroot userspace/hello.c userspace/gui/cursor.bmp userspace/tcc/tcc_includes userspace/tcc/tccdefs.h


# ---- Standard ext2-compatible userspace disk image (legacy user disks are kept untouched) ----
ROOTFS_STAGE = .rootfs-stage2
$(ROOTFS_IMAGE): $(ROOTFS_TOOL) tests/test_ext2_mkfs_compat.py $(INITRD_TARGETS)
	@echo "[ROOTFS] Building $@ from sysroot"
	@rm -rf $(ROOTFS_STAGE)
	@mkdir -p $(ROOTFS_STAGE)
	@cp -a sysroot/. $(ROOTFS_STAGE)/
	@python3 $(ROOTFS_TOOL) $@ $(ROOTFS_STAGE)
	@rm -rf $(ROOTFS_STAGE)

.PHONY: rootfs-check
rootfs-check: $(ROOTFS_IMAGE) tests/test_ext2_mkfs_compat.py
	@python3 tests/test_ext2_mkfs_compat.py $(ROOTFS_IMAGE)

rootfs: $(ROOTFS_IMAGE) rootfs-check

$(ISO_IMAGE): kernel.bin $(INITRD) boot/limine.conf $(LIMINE_DIR) Pine/Pine tools/hello.elf
	@echo "[ISO] Creating hybrid image $@ (Limine BIOS + UEFI)..."
	@rm -rf $(ISO_DIR)
	@mkdir -p $(ISO_DIR)/boot/limine
	@mkdir -p $(ISO_DIR)/EFI/BOOT
	@mkdir -p $(ISO_DIR)/pine/examples
	@mkdir -p $(ISO_DIR)/docs

	@cp kernel.bin               $(ISO_DIR)/boot/kernel.bin
	@cp $(INITRD)                $(ISO_DIR)/boot/pinex.initrd
	@cp boot/limine.conf         $(ISO_DIR)/boot/limine.conf
	@mkdir -p $(ISO_DIR)/bin
	@cp tools/hello.elf         $(ISO_DIR)/bin/hello.elf 2>/dev/null || echo "[WARN] hello.elf not found"

	@cp Pine/Pine               $(ISO_DIR)/pine/Pine 2>/dev/null || echo "[WARN] Pine compiler not found"
	@cp Pine/examples/*.pi       $(ISO_DIR)/pine/examples/ 2>/dev/null || echo "[WARN] No Pine examples"

	@cp docs/*.txt               $(ISO_DIR)/docs/ || { echo "[WARN] No docs"; mkdir -p $(ISO_DIR)/docs; }

ifeq ($(ENABLE_TOOLCHAIN),1)
	@echo "[TC]   Including toolchain in ISO..."
	@mkdir -p $(ISO_DIR)/usr/include $(ISO_DIR)/usr/lib $(ISO_DIR)/toolchain
	@cp -r toolchain/crt/*.o     $(ISO_DIR)/usr/lib/ 2>/dev/null || true
	@cp -r toolchain/build/*.a   $(ISO_DIR)/usr/lib/ 2>/dev/null || true
	@cp -r toolchain/libpinex/*.h $(ISO_DIR)/usr/include/ 2>/dev/null || true
	@cp toolchain/crt/pinex.ld $(ISO_DIR)/toolchain/ 2>/dev/null || true
	@cp toolchain/Makefile       $(ISO_DIR)/toolchain/ 2>/dev/null || true
	@if [ -d toolchain/cross ]; then \
	cp -r toolchain/cross $(ISO_DIR)/toolchain/; \
	echo "[TC]   Cross-compiler included"; \
	fi
	@echo "[TC]   Toolchain files copied"
endif

	@cp $(LIMINE_DIR)/limine-bios-cd.bin  $(ISO_DIR)/boot/limine/ || { echo "Error: limine-bios-cd.bin not found"; exit 1; }
	@cp $(LIMINE_DIR)/limine-uefi-cd.bin  $(ISO_DIR)/boot/limine/ || { echo "Error: limine-uefi-cd.bin not found"; exit 1; }
	@cp $(LIMINE_DIR)/limine-bios.sys     $(ISO_DIR)/boot/limine/ || { echo "Error: limine-bios.sys not found"; exit 1; }
	@cp $(LIMINE_DIR)/BOOTX64.EFI         $(ISO_DIR)/EFI/BOOT/    || { echo "Error: BOOTX64.EFI not found"; exit 1; }

	@xorriso -as mkisofs \
	-R -r -J -V "Pinex" \
	-b boot/limine/limine-bios-cd.bin \
	-no-emul-boot -boot-load-size 4 -boot-info-table \
	--efi-boot boot/limine/limine-uefi-cd.bin \
	-efi-boot-part --efi-boot-image --protective-msdos-label \
	$(ISO_DIR) -o $@ || { echo "xorriso error"; exit 1; }

	@if [ -f $(LIMINE_DIR)/limine ]; then \
	$(LIMINE_DIR)/limine bios-install $@ || echo "[WARN] limine bios-install skipped"; \
	else \
	echo "[WARN] limine bios-install skipped (not found)"; \
	fi

	@echo "[ISO] Done: $@ (supports UEFI and legacy BIOS)"
	@ls -lh $@

# ---- GRUB (multiboot2) ISO ----

$(GRUB_ISO): kernel-grub.bin $(INITRD) grub/grub.cfg
	@rm -rf $(GRUB_ISO_DIR)
	@mkdir -p $(GRUB_ISO_DIR)/boot/grub
	@cp kernel-grub.bin    $(GRUB_ISO_DIR)/boot/kernel.bin
	@cp $(INITRD)         $(GRUB_ISO_DIR)/boot/pinex.initrd
	@cp grub/grub.cfg      $(GRUB_ISO_DIR)/boot/grub/grub.cfg
	@echo "[GRUB] Creating $@ (multiboot2, BIOS + UEFI)..."
	@grub-mkrescue -o $@ $(GRUB_ISO_DIR) --themes= --fonts= 2>/dev/null || \
	{ echo "[GRUB] grub-mkrescue failed"; exit 1; }
	@echo "[GRUB] Done: $@"
	@ls -lh $@

# ---- STAGE 3: public userspace ABI + libc sysroot ----
ABI_HEADERS = \
	sysroot/usr/include/pinex/syscall.h \
	sysroot/usr/include/unistd.h \
	sysroot/usr/include/fcntl.h \
	sysroot/usr/include/errno.h \
	sysroot/usr/include/stdio.h \
	sysroot/usr/include/stdlib.h \
	sysroot/usr/include/string.h \
	sysroot/usr/include/time.h \
	sysroot/usr/include/sys/stat.h \
	sysroot/usr/include/sys/mman.h
ABI_LIBS = sysroot/usr/lib/libpinex.a sysroot/usr/lib/libc.a sysroot/usr/lib/libpinex.so

sysroot/usr/include/pinex/syscall.h: include/pinex/syscall.h
	@mkdir -p $(@D)
	@cp $< $@

sysroot/usr/include/unistd.h: toolchain/headers/unistd.h
	@mkdir -p $(@D)
	@cp $< $@

sysroot/usr/include/fcntl.h: toolchain/headers/fcntl.h
	@mkdir -p $(@D)
	@cp $< $@

sysroot/usr/include/errno.h: toolchain/headers/errno.h
	@mkdir -p $(@D)
	@cp $< $@

sysroot/usr/include/stdio.h: toolchain/headers/stdio.h
	@mkdir -p $(@D)
	@cp $< $@

sysroot/usr/include/stdlib.h: toolchain/headers/stdlib.h
	@mkdir -p $(@D)
	@cp $< $@

sysroot/usr/include/string.h: toolchain/headers/string.h
	@mkdir -p $(@D)
	@cp $< $@

sysroot/usr/include/time.h: toolchain/headers/time.h
	@mkdir -p $(@D)
	@cp $< $@

sysroot/usr/include/sys/stat.h: toolchain/headers/sys/stat.h
	@mkdir -p $(@D)
	@cp $< $@

sysroot/usr/include/sys/mman.h: toolchain/headers/sys/mman.h
	@mkdir -p $(@D)
	@cp $< $@

sysroot/usr/lib/libpinex.a: toolchain/build/libpinex.a
	@mkdir -p $(@D)
	@cp $< $@

sysroot/usr/lib/libc.a: toolchain/build/libpinex.a
	@mkdir -p $(@D)
	@cp $< $@

# TinyCC -run resolves -lc from its configured search paths. Keep a copy in
# /lib as well as /usr/lib so it works on both the initrd bootstrap namespace
# and the normal rootfs namespace.
sysroot/lib/libc.a: sysroot/usr/lib/libc.a
	@mkdir -p $(@D)
	@cp $< $@

# Shared libc for normal filesystem userspace. Keep /lib/libpinex.so as the
# bootstrap copy and also install the same SONAME into /usr/lib for Stage 4.
sysroot/usr/lib/libpinex.so: toolchain/build/libpinex.so
	@mkdir -p $(@D)
	@cp $< $@

userspace-abi: $(ABI_HEADERS) $(ABI_LIBS)
	@echo "[ABI] Public Pinex userspace ABI + libc installed into sysroot/usr"

# Images track concrete ABI outputs; avoid depending on the phony aggregate.
$(INITRD): $(ABI_HEADERS) $(ABI_LIBS)
$(ROOTFS_IMAGE): $(ABI_HEADERS) $(ABI_LIBS)

# ---- STAGE 5: Pinex Package Manager repository + demo package ----
PMP_LIB_PACKAGE = sysroot/var/cache/pmp/pmp-libdemo-1.0.0-x86_64.pmp
PMP_PACKAGE = sysroot/var/cache/pmp/pmp-demo-1.0.0-x86_64.pmp
PMP_INDEX   = sysroot/var/lib/pmp/repo/index
INITRD_TARGETS += $(PMP_LIB_PACKAGE) $(PMP_PACKAGE) $(PMP_INDEX)
# The PMP rules are declared after the initrd/rootfs rules, so append explicit
# prerequisites as separate rules: GNU make expands the earlier variable list
# immediately while reading the Makefile.
$(INITRD): $(PMP_LIB_PACKAGE) $(PMP_PACKAGE) $(PMP_INDEX)
$(ROOTFS_IMAGE): $(PMP_LIB_PACKAGE) $(PMP_PACKAGE) $(PMP_INDEX)

$(PMP_LIB_PACKAGE): tools/mkpmp.py tools/pmp-libdemo.txt
	@mkdir -p $(@D)
	@echo "[PMP] Building $@"
	@python3 tools/mkpmp.py $@ pmp-libdemo 1.0.0 x86_64 "Pinex PMP dependency test data package" "" tools/pmp-libdemo.txt=/usr/share/pmp/libdemo.txt

$(PMP_PACKAGE): sysroot/bin/pmp-demo tools/mkpmp.py $(PMP_LIB_PACKAGE)
	@mkdir -p $(@D)
	@echo "[PMP] Building $@"
	@python3 tools/mkpmp.py $@ pmp-demo 1.0.0 x86_64 "Pinex Package Manager demonstration package" "pmp-libdemo>=1.0.0" sysroot/bin/pmp-demo=/usr/bin/pmp-demo

$(PMP_INDEX): $(PMP_PACKAGE) $(PMP_LIB_PACKAGE)
	@mkdir -p $(@D)
	@echo "pmp-demo|1.0.0|x86_64|/var/cache/pmp/pmp-demo-1.0.0-x86_64.pmp|pmp-libdemo>=1.0.0|" > $@
	@echo "pmp-libdemo|1.0.0|x86_64|/var/cache/pmp/pmp-libdemo-1.0.0-x86_64.pmp|" >> $@
	@echo "[PMP] Repository index: $@"

USR_BIN_CFLAGS = -std=c11 -Wl,--no-dynamic-linker -nostdlib -fno-pic -fno-pie -mcmodel=large -fno-stack-protector -ffreestanding -fomit-frame-pointer -I sysroot/usr/include -I toolchain/headers
RING3_GUI_CFLAGS = $(filter-out -I sysroot/usr/include -I toolchain/headers,$(USR_BIN_CFLAGS))

.PRECIOUS: $(USR_BIN_TARGETS)

arch/x86_64/boot/%.o: arch/x86_64/boot/%.asm
	@mkdir -p "$(@D)"
	@echo "[AS] $<"
	@$(KAS) -f elf64 $< -o $@

arch/x86_64/core/%.o: arch/x86_64/core/%.c include/version.h
	@mkdir -p "$(@D)"
	@echo "[CC] $<"
	@$(KCC) $(KCFLAGS) -c $< -o $@

arch/x86_64/core/%.o: arch/x86_64/core/%.asm
	@mkdir -p "$(@D)"
	@echo "[AS] $<"
	@$(KAS) -f elf64 $< -o $@

arch/x86_64/boot/%.o: arch/x86_64/boot/%.c
	@mkdir -p "$(@D)"
	@echo "[CC] $<"
	@$(KCC) $(KCFLAGS) -c $< -o $@

arch/x86_64/drivers/%.o: arch/x86_64/drivers/%.c
	@mkdir -p "$(@D)"
	@echo "[CC] $<"
	@$(KCC) $(KCFLAGS) -c $< -o $@

kernel/core/%.o: kernel/core/%.c include/version.h
	@mkdir -p "$(@D)"
	@echo "[CC] $<"
	@$(KCC) $(KCFLAGS) -c $< -o $@

kernel/core/kernel.o: $(LIMINE_DIR) kernel/core/initrd.h

kernel/dev/%.o: kernel/dev/%.c
	@mkdir -p "$(@D)"
	@echo "[CC] $<"
	@$(KCC) $(KCFLAGS) -c $< -o $@
	
kernel/drivers/%.o: kernel/drivers/%.c
	@mkdir -p "$(@D)"
	@echo "[CC] $<"
	@$(KCC) $(KCFLAGS) -c $< -o $@

kernel/net/%.o: kernel/net/%.c
	@mkdir -p "$(@D)"
	@echo "[CC] $<"
	@$(KCC) $(KCFLAGS) -c $< -o $@

kernel/fs/%.o: kernel/fs/%.c
	@mkdir -p "$(@D)"
	@echo "[CC] $<"
	@$(KCC) $(KCFLAGS) -c $< -o $@

kernel/shell/%.o: kernel/shell/%.c include/gcc_version.h
	@mkdir -p "$(@D)"
	@echo "[CC] $<"
	@$(KCC) $(KCFLAGS) -c $< -o $@

kernel/font/%.o: kernel/font/%.c
	@mkdir -p "$(@D)"
	@echo "[CC] $<"
	@$(KCC) $(KCFLAGS) -c $< -o $@

# GUI draws via kernel VGA/FB/mouse — stays in ring-0; /bin/gui enters via SYS_GUI
userspace/gui/gui.o: userspace/gui/gui.c userspace/gui/gui.h
	@mkdir -p "$(@D)"
	@echo "[CC] $<"
	@$(KCC) $(KCFLAGS) -c $< -o $@

run: $(ISO_IMAGE) $(ROOTFS_IMAGE) rootfs-check
	@if [ -z "$(OVMF)" ]; then \
	exit 1; \
	fi
	@echo "[QEMU] UEFI (OVMF) → $(ISO_IMAGE)"
	@echo "      OVMF: $(OVMF)"
	@qemu-system-x86_64 \
	-bios $(OVMF) \
	-cdrom $(ISO_IMAGE) \
	-m 2048 \
	-no-reboot \
	-no-shutdown \
	-serial stdio \
	-vga std \
	-device ich9-ahci,id=ahci \
	-drive file=$(ROOTFS_IMAGE),format=raw,if=none,id=rootdisk \
	-device ide-hd,drive=rootdisk,bus=ahci.0

run-bios: $(ISO_IMAGE) $(ROOTFS_IMAGE) rootfs-check
	@echo "[QEMU] Legacy BIOS → $(ISO_IMAGE)"
	@qemu-system-x86_64 \
	-cdrom $(ISO_IMAGE) \
	-m 128M \
	-no-reboot \
	-no-shutdown \
	-serial stdio \
	-vga std \
	-device ich9-ahci,id=ahci \
	-drive file=$(ROOTFS_IMAGE),format=raw,if=none,id=rootdisk \
	-device ide-hd,drive=rootdisk,bus=ahci.0

# ---- GRUB ISO run targets (multiboot2) ----
run-grub: $(GRUB_ISO) $(ROOTFS_IMAGE) rootfs-check
	@if [ -z "$(OVMF)" ]; then echo "[!] OVMF not found."; exit 1; fi
	@echo "[QEMU] UEFI (OVMF) → $(GRUB_ISO)"
	@qemu-system-x86_64 \
	-bios $(OVMF) \
	-cdrom $(GRUB_ISO) \
	-m 2048 \
	-no-reboot \
	-no-shutdown \
	-serial stdio \
	-vga std \
	-device ich9-ahci,id=ahci \
	-drive file=$(ROOTFS_IMAGE),format=raw,if=none,id=rootdisk \
	-device ide-hd,drive=rootdisk,bus=ahci.0

run-grub-bios: $(GRUB_ISO) $(ROOTFS_IMAGE) rootfs-check
	@echo "[QEMU] Legacy BIOS → $(GRUB_ISO)"
	@qemu-system-x86_64 \
	-cdrom $(GRUB_ISO) \
	-m 256M \
	-no-reboot \
	-no-shutdown \
	-serial stdio \
	-vga std \
	-device ich9-ahci,id=ahci \
	-drive file=$(ROOTFS_IMAGE),format=raw,if=none,id=rootdisk \
	-device ide-hd,drive=rootdisk,bus=ahci.0

# ---- QEMU network testing (e1000 + slirp) ----
QEMU_NET_ARGS = -device e1000,netdev=n1 \
	-netdev user,id=n1,hostfwd=udp::1234-:1234

run-net: $(ISO_IMAGE) $(ROOTFS_IMAGE) rootfs-check
	@echo "[NET] Rebuilding kernel+ISO with QEMU slirp config (guest 10.0.2.15/24 gw 10.0.2.2)..."
	@rm -f kernel/net/net.o kernel.bin
	$(MAKE) kernel.bin $(ISO_IMAGE) NET_QEMU=1
	@if [ -z "$(OVMF)" ]; then echo "[!] OVMF not found."; exit 1; fi
	@echo "[QEMU] UEFI (OVMF) + e1000 (slirp) → $(ISO_IMAGE)"
	@echo "       in guest:  /bin/ping 10.0.2.2"
	@echo "       UDP echo:  nc -u -l -p 9999    # term1"
	@echo "                  echo hello | nc -u -p 9999 127.0.0.1 1234   # term2"
	@qemu-system-x86_64 \
	-bios $(OVMF) \
	-cdrom $(ISO_IMAGE) \
	-m 2048 \
	-no-reboot \
	-no-shutdown \
	-serial stdio \
	-vga std \
	-device ich9-ahci,id=ahci \
	-drive file=$(ROOTFS_IMAGE),format=raw,if=none,id=rootdisk \
	-device ide-hd,drive=rootdisk,bus=ahci.0 \
	$(QEMU_NET_ARGS) || true
	@echo "[NET] Restoring default LAN build (QEMU network objects were rebuilt)..."
	@rm -f kernel/net/net.o kernel/net/tcp.o kernel.bin
	$(MAKE) kernel.bin $(ISO_IMAGE)

run-net-bios: $(ISO_IMAGE) $(ROOTFS_IMAGE) rootfs-check
	@echo "[NET] Rebuilding kernel+ISO with QEMU slirp config (guest 10.0.2.15/24 gw 10.0.2.2)..."
	@rm -f kernel/net/net.o kernel.bin
	$(MAKE) kernel.bin $(ISO_IMAGE) NET_QEMU=1
	@echo "[QEMU] Legacy BIOS + e1000 (slirp) → $(ISO_IMAGE)"
	@echo "       in guest:  /bin/ping 10.0.2.2"
	@qemu-system-x86_64 \
	-cdrom $(ISO_IMAGE) \
	-m 128M \
	-no-reboot \
	-no-shutdown \
	-serial stdio \
	-vga std \
	-device ich9-ahci,id=ahci \
	-drive file=$(ROOTFS_IMAGE),format=raw,if=none,id=rootdisk \
	-device ide-hd,drive=rootdisk,bus=ahci.0 \
	$(QEMU_NET_ARGS) || true
	@echo "[NET] Restoring default LAN build (QEMU network objects were rebuilt)..."
	@rm -f kernel/net/net.o kernel/net/tcp.o kernel.bin
	$(MAKE) kernel.bin $(ISO_IMAGE)

debug: $(ISO_IMAGE)
	@if [ -z "$(OVMF)" ]; then echo "[!] OVMF not found."; exit 1; fi
	@echo "[QEMU] Debug (GDB :1234) → $(ISO_IMAGE)"
	@echo "   In another terminal:  gdb -ex 'target remote :1234' kernel.bin"
	@qemu-system-x86_64 \
	-bios $(OVMF) \
	-cdrom $(ISO_IMAGE) \
	-m 128M \
	-no-reboot \
	-no-shutdown \
	-vga std \
	-s -S

info: kernel.bin
	@echo "=== Pinex Build Info ==="
	@size kernel.bin
	@echo "kernel.bin : $$(wc -c < kernel.bin) bytes (ELF64)"
	@[ -f "$(ISO_IMAGE)" ] && echo "$(ISO_IMAGE): $$(wc -c < $(ISO_IMAGE)) bytes" || true
	@echo ""
	@echo "Toolchain:"
	@echo "  CC: $(KCC) $$($(KCC) --version | head -1)"
	@echo "  AS: $(KAS) $$($(KAS) --version | head -1)"

clean:
	@echo "[CLN] Cleaning..."
	@rm -f $(ROOTFS_IMAGE) $(FAT32_TEST_IMAGE)
	@rm -rf $(ISO_IMAGE) $(INITRD) kernel.bin kernel-grub.bin $(ALL_OBJS) $(ISO_DIR) $(LIMINE_DIR) sysroot
	@rm -rf $(GRUB_ISO) $(GRUB_ISO_DIR)
	@echo "[CLN] Done."

# ---- Optional toolchain (libpinex.a + crt objects) ----
toolchain: userspace-abi
	@echo "[TC]  Pinex libc/CRT already built and installed into sysroot/usr"

toolchain/build/libpinex.a: include/pinex/syscall.h toolchain/libpinex/syscall.h toolchain/libpinex/syscall.S toolchain/libpinex/libpinex.c toolchain/libpinex/stdio.c toolchain/libpinex/malloc.c toolchain/libpinex/printf.c toolchain/libpinex/string_ext.c
	@$(MAKE) -C toolchain all

# ---- Full GCC+binutils cross-compiler (requires internet + time) ----
gcc-binutils:
	@echo "[TC]  Building GCC + binutils cross-compiler for Pinex..."
	@echo "[TC]  This downloads and builds from source — may take >30 minutes."
	@cd toolchain && bash build-toolchain.sh

include/hello_elf.h: tools/hello.elf
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@

sysroot/sbin/init: userspace/init/init.c
	@mkdir -p sysroot/sbin
	@echo "[CC] userspace/init/init.c"
	$(CC) -T toolchain/crt/pinex.ld -o $@ \
	userspace/init/init.c \
	-nostdlib -static -fno-pic -mcmodel=large -ffreestanding -fno-stack-protector

include/init_elf.h: sysroot/sbin/init
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ init_elf

toolchain/build/interp.o: toolchain/crt/interp.S
	@mkdir -p toolchain/build
	@$(AS) -o $@ $<

sysroot/bin/pmp: userspace/bin/pmp_remote.inc userspace/bin/pmp_core.h userspace/bin/pmp_sha256.h

sysroot/bin/pmp-demo: userspace/bin/pmp_demo.c toolchain/build/interp.o toolchain/build/libpinex.a $(ABI_HEADERS) $(ABI_LIBS)
	@mkdir -p sysroot/bin
	@echo "[CC] userspace/bin/pmp_demo.c"
	$(CC) $(USR_BIN_CFLAGS) -T toolchain/crt/pinex.ld -o $@ \
	userspace/bin/pmp_demo.c \
	toolchain/build/interp.o \
	-I toolchain/libpinex \
	-L toolchain/build -lpinex \
	-nostdlib -static
	$(OBJCOPY) --remove-section=.interp --remove-section=.dynamic \
	--remove-section=.dynsym --remove-section=.dynstr \
	--remove-section=.gnu.hash --remove-section=.rela.plt \
	--remove-section=.rela.dyn --remove-section=.got.plt \
	--remove-section=.plt --remove-section=.note.gnu.build-id \
	--remove-section=.note.gnu.property \
	$@

sysroot/bin/%: userspace/bin/%.c toolchain/build/interp.o toolchain/build/libpinex.a $(ABI_HEADERS) $(ABI_LIBS)
	@mkdir -p sysroot/bin
	@echo "[CC] userspace/bin/$*.c"
	$(CC) $(USR_BIN_CFLAGS) -T toolchain/crt/pinex.ld -o $@ \
	userspace/bin/$*.c \
	toolchain/build/interp.o \
	-I toolchain/libpinex \
	-L toolchain/build -lpinex \
	-nostdlib -static
	$(OBJCOPY) --remove-section=.interp --remove-section=.dynamic \
	--remove-section=.dynsym --remove-section=.dynstr \
	--remove-section=.gnu.hash --remove-section=.rela.plt \
	--remove-section=.rela.dyn --remove-section=.got.plt \
	--remove-section=.plt --remove-section=.note.gnu.build-id \
	--remove-section=.note.gnu.property \
	$@

 include/%_elf.h: sysroot/bin/%
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ $(notdir $*)_elf

 # ring-3 GUI cursor bitmap: эмбеддится в VFS как /gui/cursor.bmp.
 # Чтобы заменить курсор — поменяйте userspace/gui/cursor.bmp и пересоберите.
 include/cursor_bmp.h: userspace/gui/cursor.bmp
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ cursor_bmp

# ring-3 GUI: собирается как userspace-процесс из userspace/gui/gui.c,
# shim-заголовки в userspace/gui/ring3_inc эмулируют ядерные API (fb/mouse/rtc)
# поверх syscall SYS_MOUSE / SYS_FB_MAP / SYS_FB_INFO.
sysroot/bin/gui: userspace/gui/gui.c userspace/gui/gfx.c toolchain/build/interp.o toolchain/build/libpinex.a $(ABI_HEADERS) $(ABI_LIBS)
	@mkdir -p sysroot/bin
	@echo "[CC] ring-3 GUI (userspace/gui/gui.c)"
	$(CC) $(RING3_GUI_CFLAGS) -T toolchain/crt/pinex.ld -o $@ \
	userspace/gui/gui.c \
	userspace/gui/gfx.c \
	userspace/gui/bmp.c \
	kernel/font/font_data.c \
	toolchain/build/interp.o \
	-Iuserspace/gui/ring3_inc -I toolchain/libpinex -Iinclude \
	-L toolchain/build -lpinex \
	-nostdlib -static
	$(OBJCOPY) --remove-section=.interp --remove-section=.dynamic \
	--remove-section=.dynsym --remove-section=.dynstr \
	--remove-section=.gnu.hash --remove-section=.rela.plt \
	--remove-section=.rela.dyn --remove-section=.got.plt \
	--remove-section=.plt --remove-section=.note.gnu.build-id \
	--remove-section=.note.gnu.property \
	$@

# ring-3 графический терминал: собирается как userspace-процесс из
# userspace/gui/gterm.c, shim-заголовки эмулируют ядерные API поверх
# syscall SYS_FB_MAP / SYS_FB_INFO / SYS_KEYBOARD.
sysroot/bin/gterm: userspace/gui/gterm.c toolchain/build/interp.o toolchain/build/libpinex.a $(ABI_HEADERS) $(ABI_LIBS)
	@mkdir -p sysroot/bin
	@echo "[CC] ring-3 gterm (userspace/gui/gterm.c)"
	$(CC) $(RING3_GUI_CFLAGS) -T toolchain/crt/pinex.ld -o $@ \
	userspace/gui/gterm.c \
	kernel/font/font_data.c \
	toolchain/build/interp.o \
	-Iuserspace/gui/ring3_inc -I toolchain/libpinex -Iinclude \
	-L toolchain/build -lpinex \
	-nostdlib -static
	$(OBJCOPY) --remove-section=.interp --remove-section=.dynamic \
	--remove-section=.dynsym --remove-section=.dynstr \
	--remove-section=.gnu.hash --remove-section=.rela.plt \
	--remove-section=.rela.dyn --remove-section=.got.plt \
	--remove-section=.plt --remove-section=.note.gnu.build-id \
	--remove-section=.note.gnu.property \
	$@

 include/sh_elf.h: sysroot/bin/sh
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ sh_elf

sysroot/bin/sh: userspace/bin/acsh.c toolchain/build/interp.o toolchain/build/libpinex.a
	@mkdir -p sysroot/bin
	@echo "[CC] userspace/bin/acsh.c (as /bin/sh)"
	$(CC) $(USR_BIN_CFLAGS) -T toolchain/crt/pinex.ld -o $@ \
	userspace/bin/acsh.c \
	toolchain/build/interp.o \
	-I toolchain/libpinex \
	-L toolchain/build -lpinex \
	-nostdlib -static
	$(OBJCOPY) --remove-section=.interp --remove-section=.dynamic \
	--remove-section=.dynsym --remove-section=.dynstr \
	--remove-section=.gnu.hash --remove-section=.rela.plt \
	--remove-section=.rela.dyn --remove-section=.got.plt \
	--remove-section=.plt --remove-section=.note.gnu.build-id \
	--remove-section=.note.gnu.property \
	$@

include/version.h:
	@mkdir -p include
	@echo "// Auto-generated version header" > $@
	@echo "#ifndef VERSION_H" >> $@
	@echo "#define VERSION_H" >> $@
	@echo "" >> $@
	@echo "#define OS_NAME   \"Pinex\"" >> $@
	@echo "#define OS_VER    \"0.0.1\"" >> $@
	@echo "#define OS_CODE   \"Matsu\"" >> $@
	@echo "" >> $@
	@echo "#endif" >> $@
	@echo "[GEN] $@"

# Stage 3 libc/ABI conformance smoke test: this binary uses only public
# standard-style headers plus libc wrappers; no direct syscall() calls.
sysroot/bin/abi_test: userspace/bin/abi_test.c toolchain/build/interp.o toolchain/build/libpinex.a toolchain/crt/crt0.o $(ABI_HEADERS) $(ABI_LIBS)
	@mkdir -p sysroot/bin
	@echo "[CC] userspace/bin/abi_test.c (public Pinex libc ABI)"
	$(CC) $(USR_BIN_CFLAGS) -T toolchain/crt/pinex.ld -o $@ \
	userspace/bin/abi_test.c toolchain/crt/crt0.o toolchain/build/interp.o \
	-I sysroot/usr/include -I toolchain/headers -L toolchain/build -lpinex \
	-nostdlib -static
	$(OBJCOPY) --remove-section=.interp --remove-section=.dynamic \
	--remove-section=.dynsym --remove-section=.dynstr \
	--remove-section=.gnu.hash --remove-section=.rela.plt \
	--remove-section=.rela.dyn --remove-section=.got.plt \
	--remove-section=.plt --remove-section=.note.gnu.build-id \
	--remove-section=.note.gnu.property $@

include/abi_test_elf.h: sysroot/bin/abi_test
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ abi_test_elf

# ---- libpinex.so ----
sysroot/lib/libpinex.so: toolchain/build/libpinex.so
	@mkdir -p sysroot/lib
	@cp $< $@

include/libpinex_elf.h: sysroot/lib/libpinex.so
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ libpinex_elf

# ---- ld.so (dynamic linker) ----
sysroot/lib/ld.so: toolchain/ldso/ldso.c
	@mkdir -p sysroot/lib
	@echo "[CC] toolchain/ldso/ldso.c"
	$(CC) -T toolchain/ldso/ldso.ld -o $@ \
	toolchain/ldso/ldso.c \
	-nostdlib -static -fno-pic -mcmodel=large -fno-stack-protector -ffreestanding

include/ldso_elf.h: sysroot/lib/ld.so
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ ldso_elf

# ---- Dynamic test binary ----
sysroot/bin/dyn_test: userspace/bin/dyn_test.c toolchain/build/libpinex.so toolchain/crt/crt0.o $(ABI_HEADERS) $(ABI_LIBS)
	@mkdir -p sysroot/bin
	@echo "[CC] userspace/bin/dyn_test.c (dynamic)"
	$(CC) -std=c11 -nostdlib -ffreestanding -fno-stack-protector -fPIC -fno-plt -mcmodel=small \
		-T toolchain/crt/pinex.ld -Wl,--dynamic-linker=/lib/ld.so -Wl,-Bdynamic \
		-o $@ userspace/bin/dyn_test.c toolchain/crt/crt0.o -L toolchain/build -lpinex

include/dyn_test_elf.h: sysroot/bin/dyn_test
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ dyn_test_elf

# ---- TinyC Compiler for Pinex ----
TCC_CFLAGS = -O2 -fno-stack-protector -fno-plt -fno-pic -fno-pie -mcmodel=small -Wall -Wno-unused-result -Wno-pointer-sign \
	-Wno-builtin-declaration-mismatch -Wno-int-conversion -Wno-incompatible-pointer-types \
	-Wno-implicit-function-declaration -nostdinc -I/usr/lib/gcc/x86_64-linux-gnu/12/include \
	-DTCC_TARGET_X86_64 -DCONFIG_TCC_STATIC=1 -DCONFIG_TCC_BCHECK=0 -DCONFIG_TCC_BACKTRACE=0 \
	-DONE_SOURCE=1 -DTARGETOS_Pinex=1 \
	-I userspace/tcc -I toolchain/libpinex -I userspace/tcc/tcc_includes \
	-m64

userspace/tcc/tcc.o: userspace/tcc/tcc.c userspace/tcc/config.h userspace/tcc/tcc.h
	@mkdir -p userspace/tcc
	@echo "[CC] userspace/tcc/tcc.c"
	$(CC) $(TCC_CFLAGS) -c -o $@ $<

sysroot/bin/tcc: userspace/tcc/tcc.o toolchain/build/libpinex.a toolchain/crt/crt0.o
	@mkdir -p sysroot/bin
	@echo "[LD] tcc (static, via pinex.ld + strip)"
	$(CC) -T toolchain/crt/pinex.ld -o $@ \
	userspace/tcc/tcc.o \
	toolchain/crt/crt0.o \
	-L toolchain/build -lpinex \
	-nostdlib -static
	$(OBJCOPY) --remove-section=.interp --remove-section=.dynamic \
	--remove-section=.dynsym --remove-section=.dynstr \
	--remove-section=.gnu.hash --remove-section=.rela.plt \
	--remove-section=.rela.dyn --remove-section=.got.plt \
	--remove-section=.plt --remove-section=.note.gnu.build-id \
	--remove-section=.note.gnu.property \
	$@

include/tcc_elf.h: sysroot/bin/tcc
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ tcc_elf

# ---- runmain.o: runtime glue for `tcc -run` (searched as /bin/runmain.o) ----
userspace/tcc/runmain.o: userspace/tcc/runmain.c
	@mkdir -p userspace/tcc
	@echo "[CC] userspace/tcc/runmain.c"
	$(CC) -m64 -ffreestanding -fno-stack-protector -fno-pic -fno-pie -c -o $@ $<

sysroot/bin/runmain.o: userspace/tcc/runmain.o
	@mkdir -p sysroot/bin
	@cp $< $@

include/runmain_elf.h: sysroot/bin/runmain.o
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ runmain_elf

# ---- tcc runtime include headers (tccdefs.h + tcc_includes) packed for VFS ----
include/tcc_include.h: userspace/tcc/tccdefs.h $(shell find userspace/tcc/tcc_includes -type f) tools/inc2hdr.py
	@echo "[GEN] $@"
	@python3 tools/inc2hdr.py $@ \
	userspace/tcc/tcc_includes:: \
	userspace/tcc/tccdefs.h::tccdefs.h

# ---- tcc runtime support libraries (libc.a + libtcc1.a) for `tcc -run` ----
userspace/tcc/lib/libtcc1.a: userspace/tcc/lib/libtcc1.c userspace/tcc/lib/va_list.c userspace/tcc/lib/alloca.S
	@mkdir -p userspace/tcc/lib
	@echo "[CC] libtcc1 runtime objects"
	@$(CC) -O2 -fno-stack-protector -fno-pic -fno-pie -c -o userspace/tcc/lib/libtcc1.o userspace/tcc/lib/libtcc1.c
	@$(CC) -O2 -fno-stack-protector -fno-pic -fno-pie -c -o userspace/tcc/lib/va_list.o userspace/tcc/lib/va_list.c
	@$(CC) -O2 -fno-stack-protector -fno-pic -fno-pie -c -o userspace/tcc/lib/alloca.o userspace/tcc/lib/alloca.S
	@$(AR) rcs $@ userspace/tcc/lib/libtcc1.o userspace/tcc/lib/va_list.o userspace/tcc/lib/alloca.o

sysroot/lib/libtcc1.a: userspace/tcc/lib/libtcc1.a
	@mkdir -p sysroot/lib
	@cp $< $@

include/libtcc1_elf.h: sysroot/lib/libtcc1.a
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ libtcc1_elf

include/libc_elf.h: toolchain/build/libpinex.a
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ libc_elf

# ---- user test source (preloaded as /home/live/test.c) ----
include/hello_c.h: userspace/hello.c tools/elf2hdr.py
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ test_c

# ---- crt objects for `tcc test.c -o test` (searched as /bin/crt{1,i,n}.o) ----
sysroot/bin/crt1.o: toolchain/crt/crt0.o
	@mkdir -p sysroot/bin
	@cp $< $@

sysroot/bin/crti.o: toolchain/crt/crti.o
	@mkdir -p sysroot/bin
	@cp $< $@

sysroot/bin/crtn.o: toolchain/crt/crtn.o
	@mkdir -p sysroot/bin
	@cp $< $@

include/crt1_elf.h: sysroot/bin/crt1.o
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ crt1_elf

include/crti_elf.h: sysroot/bin/crti.o
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ crti_elf

include/crtn_elf.h: sysroot/bin/crtn.o
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ crtn_elf

	# В конце Makefile, после правил для других программ, добавь:
sysroot/bin/fetch: userspace/bin/fetch.c toolchain/build/interp.o toolchain/build/libpinex.a
	@mkdir -p sysroot/bin
	@echo "[CC] userspace/bin/fetch.c"
	$(CC) $(USR_BIN_CFLAGS) -T toolchain/crt/pinex.ld -o $@ \
	userspace/bin/fetch.c \
	toolchain/build/interp.o \
	-I toolchain/libpinex \
	-L toolchain/build -lpinex \
	-nostdlib -static
	$(OBJCOPY) --remove-section=.interp --remove-section=.dynamic \
	--remove-section=.dynsym --remove-section=.dynstr \
	--remove-section=.gnu.hash --remove-section=.rela.plt \
	--remove-section=.rela.dyn --remove-section=.got.plt \
	--remove-section=.plt --remove-section=.note.gnu.build-id \
	--remove-section=.note.gnu.property \
	$@

include/fetch_elf.h: sysroot/bin/fetch
	@echo "[GEN] $@"
	@python3 tools/elf2hdr.py $< $@ fetch_elf
# ---- userspace/bin/ programs ----
include/gcc_version.h: Makefile
	@mkdir -p include
	@HOST_GCC=$$($(KCC) --version 2>/dev/null | head -1 || echo "none"); \
	TC="$(ENABLE_TOOLCHAIN)"; \
	if [ "$$TC" = "1" ]; then \
	TC_STR="enabled (build with ENABLE_TOOLCHAIN=1)"; \
	else \
	TC_STR="disabled (enable: ENABLE_TOOLCHAIN=1)"; \
	fi; \
	echo "// Auto-generated — GCC version info" > $@; \
	echo "#ifndef GCC_VERSION_H" >> $@; \
	echo "#define GCC_VERSION_H" >> $@; \
	echo "" >> $@; \
	echo "#define GCC_VERSION_STR   \"$$HOST_GCC\"" >> $@; \
	echo "#define GCC_TARGET_STR    \"x86_64-pinex\"" >> $@; \
	echo "#define GCC_TOOLCHAIN_STR \"$$TC_STR\"" >> $@; \
	echo "" >> $@; \
	echo "#endif" >> $@
	@echo "[GEN] $@"

