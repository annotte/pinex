
CC      ?= gcc
AS      ?= as
LD      ?= ld
CFLAGS   = -O2 -fno-stack-protector -Wall -Wno-unused-result -Wno-pointer-sign \
           -Wno-builtin-declaration-mismatch -Wno-int-conversion \
           -Wno-incompatible-pointer-types -Wno-implicit-function-declaration \
           -DTCC_TARGET_X86_64 \
           -DCONFIG_TCC_STATIC=1 \
           -DCONFIG_TCC_BCHECK=0 \
           -DCONFIG_TCC_BACKTRACE=0 \
           -DONE_SOURCE=1 \
           -DTARGETOS_Pinex=1 \
           -I. -I../../toolchain/libpinex -Itcc_includes \
           -m64 -nostdinc -I/usr/lib/gcc/x86_64-linux-gnu/12/include
LDFLAGS  = -T tcc.ld -nostdlib -static

OUT      = tcc_pinex

.PHONY: all clean

all: $(OUT)

tcc.o: tcc.c $(wildcard *.h)
	@echo "[TCC] Compiling tcc.c..."
	$(CC) $(CFLAGS) -c -o $@ $<

$(OUT): tcc.o
	@echo "[TCC] Linking (static, no interp)..."
	$(LD) $(LDFLAGS) -o $@ tcc.o \
		../../toolchain/crt/crt0.o \
		-L../../toolchain/build -lpinex

clean:
	rm -f $(OUT) tcc.o
