# dwm port scaffold. Put upstream dwm sources in src/ and implement
# xlib_kos.c before enabling the link step.
ROOT := ../..
CC ?= gcc
LD ?= ld
CFLAGS := -Os -g -m32 -std=gnu11 -ffreestanding -nostdinc -fno-builtin -fno-stack-protector \
          -fno-pie -fno-pic -mno-sse -mno-mmx -msoft-float -mpreferred-stack-boundary=2 \
          -I$(ROOT)/src/user -I.
LDFLAGS := -m elf_i386 -T $(ROOT)/src/user/user.ld
BUILD := build
DWM_SOURCES := src/dwm.c
SHIM := xlib_kos.c

all: $(BUILD)/DWM.ELF

$(BUILD)/xlib_kos.o: $(SHIM) xlib_kos.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/dwm.o: $(DWM_SOURCES) xlib_kos.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/DWM.ELF: $(BUILD)/dwm.o $(BUILD)/xlib_kos.o $(ROOT)/bin/user/start.o \
                  $(ROOT)/bin/user/runtime.o $(ROOT)/bin/user/gfx.o $(ROOT)/bin/user/kgs.o
	$(LD) $(LDFLAGS) $^ -o $@

clean:
	rm -rf $(BUILD)

.PHONY: all clean
