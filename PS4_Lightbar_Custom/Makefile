# Requires: OO_PS4_TOOLCHAIN (OpenOrbis) and GOLDHEN_SDK (built GoldHEN Plugins SDK)
TARGET := lightbar_custom
TC     := $(OO_PS4_TOOLCHAIN)
SDK    := $(GOLDHEN_SDK)
# overlay.c is intentionally excluded: main.c supplies no-op overlay functions.
SRCS   := source/main.c source/effects.c
OBJS   := $(SRCS:source/%.c=build/%.o)
CFLAGS := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -Wall -D__FINAL__=1 -D__USE_KLOG__ \
          -isysroot $(TC) -isystem $(TC)/include -I$(SDK)/include -Iinclude
LIBS   := -lGoldHEN_Hook -lSceLibcInternal -lkernel -lSceSysmodule -lScePad -lSceUserService

all: $(TARGET).prx

build/%.o: source/%.c include/app.h
	@mkdir -p build
	clang $(CFLAGS) -c -o $@ $<

$(TARGET).prx: $(OBJS)
	ld.lld -m elf_x86_64 -pie --script $(TC)/link.x -e _init --eh-frame-hdr -L$(TC)/lib -L$(SDK) \
	  $(SDK)/build/crtprx.o $(OBJS) $(LIBS) -o build/$(TARGET).elf
	$(TC)/bin/linux/create-fself -in=build/$(TARGET).elf -out=build/$(TARGET).oelf --lib=$(TARGET).prx --paid 0x3800000000000011
	cp build/$(TARGET).oelf $(TARGET).prx

clean:
	rm -rf build $(TARGET).prx

.PHONY: all clean
