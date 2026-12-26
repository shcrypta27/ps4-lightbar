# Lightbar Studio (shcrypta) - GoldHEN plugin
# Vereist: OO_PS4_TOOLCHAIN, GOLDHEN_SDK, clang, lld en llvm (llvm-ar).
# source/effects.c wordt bewust NIET meegecompileerd: main.c is volledig zelfstandig.

ifndef OO_PS4_TOOLCHAIN
$(error OO_PS4_TOOLCHAIN is niet ingesteld)
endif
ifndef GOLDHEN_SDK
$(error GOLDHEN_SDK is niet ingesteld)
endif

TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
INTDIR    := build
HOOKLIB   := $(GOLDHEN_SDK)/libGoldHEN_Hook.a

CC := clang
LD := ld.lld

CFLAGS  := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -c -O2 -Wall -Wextra -Wno-missing-field-initializers \
           -DDEBUG=0 -D__USE_KLOG__ \
           -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -I$(GOLDHEN_SDK)/include
LDFLAGS := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x -e _init --eh-frame-hdr \
           -L$(TOOLCHAIN)/lib -L$(GOLDHEN_SDK) \
           -lGoldHEN_Hook -lSceLibcInternal -lkernel -lSceSysmodule -lScePad -lSceUserService

.PHONY: all clean
all: lightbar_custom.prx

$(HOOKLIB):
	$(MAKE) -C $(GOLDHEN_SDK)

$(INTDIR)/main.o: source/main.c $(HOOKLIB)
	@mkdir -p $(INTDIR)
	$(CC) $(CFLAGS) -o $@ $<

lightbar_custom.prx: $(INTDIR)/main.o
	$(LD) $(INTDIR)/main.o $(GOLDHEN_SDK)/build/crtprx.o -o $(INTDIR)/lightbar_custom.elf $(LDFLAGS)
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(INTDIR)/lightbar_custom.elf -out=$(INTDIR)/lightbar_custom.oelf --lib=lightbar_custom.prx --paid 0x3800000000000011

clean:
	rm -rf $(INTDIR) lightbar_custom.prx
