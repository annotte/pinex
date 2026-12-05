
SYSROOT     := sysroot
CRT_DIR     := crt
LIB_DIR     := libpinex
BUILD_DIR   := build

CC    ?= gcc
AS    ?= as
AR    ?= ar
CFLAGS ?= -ffreestanding -nostdlib -fno-stack-protector -fno-pic -fno-pie -O2 -I$(LIB_DIR) -I../include

CRT_OBJS := $(CRT_DIR)/crt0.o $(CRT_DIR)/crti.o $(CRT_DIR)/crtn.o
LIB_OBJ  := $(BUILD_DIR)/libpinex.a
LIB_SRCS := $(LIB_DIR)/libpinex.c $(LIB_DIR)/malloc.c $(LIB_DIR)/printf.c \
            $(LIB_DIR)/stdio.c $(LIB_DIR)/string_ext.c
LIB_OBJS := $(patsubst $(LIB_DIR)/%.c,$(BUILD_DIR)/%.o,$(LIB_SRCS))
LIB_PIC_OBJS := $(patsubst $(LIB_DIR)/%.c,$(BUILD_DIR)/%_pic.o,$(LIB_SRCS))

.PHONY: all crt lib clean distclean

all: crt lib
	@echo "[TC]  crt0.o crti.o crtn.o  — C runtime objects"
	@echo "[TC]  libpinex.a         — Extended C library"
	@echo "[TC]"
	@echo "[TC]  To build GCC+binutils for Pinex run:"
	@echo "[TC]    make gcc-binutils    (downloads + builds)"
	@echo "[TC]    OR:  bash build-toolchain.sh"

crt: $(CRT_OBJS)

$(CRT_DIR)/crt0.o: $(CRT_DIR)/crt0.S
	@echo "[TC/AS] $(@F)"
	@$(AS) -o $@ $<

$(CRT_DIR)/crti.o: $(CRT_DIR)/crti.S
	@echo "[TC/AS] $(@F)"
	@$(AS) -o $@ $<

$(CRT_DIR)/crtn.o: $(CRT_DIR)/crtn.S
	@echo "[TC/AS] $(@F)"
	@$(AS) -o $@ $<

lib: $(LIB_OBJ) $(BUILD_DIR)/libpinex.so

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/syscall.o: $(LIB_DIR)/syscall.S | $(BUILD_DIR)
	@echo "[TC/AS] $(@F)"
	@$(AS) -o $@ $<
	@$(AS) -o $(BUILD_DIR)/syscall_pic.o $<

$(BUILD_DIR)/setjmp.o: $(LIB_DIR)/setjmp.S | $(BUILD_DIR)
	@echo "[TC/AS] $(@F)"
	@$(AS) -o $@ $<
	@$(AS) -o $(BUILD_DIR)/setjmp_pic.o $<

$(BUILD_DIR)/%.o: $(LIB_DIR)/%.c | $(BUILD_DIR)
	@echo "[TC/CC] $(@F)"
	@$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/%_pic.o: $(LIB_DIR)/%.c | $(BUILD_DIR)
	@echo "[TC/CC] $(@F) (PIC)"
	@$(CC) $(CFLAGS) -fno-plt -fPIC -c -o $@ $<

$(BUILD_DIR)/libpinex.so: $(BUILD_DIR)/syscall_pic.o $(BUILD_DIR)/setjmp_pic.o $(LIB_PIC_OBJS)
	@echo "[TC/LD] $(@F)"
	@$(CC) -shared -fPIC -o $@ $(BUILD_DIR)/syscall_pic.o $(BUILD_DIR)/setjmp_pic.o $(LIB_PIC_OBJS) \
		-nostdlib -ffreestanding -Wl,-no-dynamic-linker -Wl,-soname,libpinex.so

$(BUILD_DIR)/libpinex.a: $(BUILD_DIR)/syscall.o $(BUILD_DIR)/setjmp.o $(LIB_OBJS)
	@echo "[TC/AR] $(@F)"
	@$(AR) rcs $@ $^

clean:
	@rm -rf $(BUILD_DIR) $(CRT_OBJS)
	@echo "[TC] Cleaned"

distclean: clean
	@rm -rf gcc-* binutils-* build-gcc build-binutils
	@echo "[TC] Full clean"
