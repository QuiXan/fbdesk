# fbdesk - tiny framebuffer desktop
#
#   make                  build ./fbdesk using .config (default: musl static)
#   make menuconfig       choose libc / static / apps / compile-time defaults
#   make musl             force the static musl build
#   make sim              x86 host simulator:   ./sim
#   make test             host unit tests
#   make CROSS_COMPILE=   build for the host architecture instead of arm64

CROSS_COMPILE ?= aarch64-linux-gnu-
CC            := $(CROSS_COMPILE)gcc
HOSTCC        ?= cc
PYTHON        ?= python3

CFLAGS        ?= -Os
COMMON_CFLAGS := -std=gnu11 -Wall -Wextra -Wno-unused-parameter $(CFLAGS)
TARGET_CFLAGS := $(COMMON_CFLAGS) -ffunction-sections -fdata-sections \
                 -fno-asynchronous-unwind-tables -fno-unwind-tables \
                 -fno-ident -fno-stack-protector
TARGET_LDFLAGS := -no-pie -Wl,--gc-sections \
                  -Wl,--build-id=none -Wl,-z,noseparate-code -s

-include .config
CONFIG_LIBC ?= musl
CONFIG_STATIC ?= y

ifeq ($(CONFIG_STATIC),y)
GLIBC_LDFLAGS := -static $(TARGET_LDFLAGS)
else
GLIBC_LDFLAGS := $(TARGET_LDFLAGS)
endif

LANG_SRC   := src/lang.c
ifeq ($(CONFIG_LANG_ZH_CN),y)
LANG_SRC   += src/lang-zh_cn.c src/font_zh_cn.c
endif
UI_SRC     := src/gfx.c src/sysinfo.c src/vt.c src/pty.c src/config.c \
              src/theme.c src/ui_kit.c src/home.c src/wifi.c src/keyboard.c src/terminal.c src/ui.c \
              $(LANG_SRC)
TARGET_SRC := $(UI_SRC) src/input.c src/fbdev.c src/calib.c src/main.c

.PHONY: all menuconfig musl sim test clean install

all: fbdesk

src/build_config.h: .config scripts/gen_build_config.py
	$(PYTHON) scripts/gen_build_config.py

fbdesk: $(TARGET_SRC) src/build_config.h $(wildcard src/*.h) .config
ifeq ($(CONFIG_LIBC),musl)
	SRC="$(TARGET_SRC)" STATIC="$(CONFIG_STATIC)" sh scripts/build-musl.sh
else
	$(CC) $(TARGET_CFLAGS) $(GLIBC_LDFLAGS) -o $@ $(TARGET_SRC)
endif

menuconfig:
	$(PYTHON) scripts/menuconfig.py

musl:
	$(MAKE) -B CONFIG_LIBC=musl CONFIG_STATIC=y fbdesk

sim: $(UI_SRC) tools/sim.c src/build_config.h $(wildcard src/*.h)
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter \
		-o $@ tools/sim.c $(UI_SRC)

test: sim
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter \
		-o tests/test_input tests/test_input.c -lm
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter \
		-o tests/test_vt tests/test_vt.c src/vt.c src/gfx.c $(LANG_SRC)
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter \
		-o tests/test_calib tests/test_calib.c src/fbdev.c src/input.c \
		src/gfx.c src/config.c src/theme.c $(LANG_SRC) -lm
	./tests/test_input
	./tests/test_vt
	./tests/test_calib

install: fbdesk
	install -D -m 0755 fbdesk $(DESTDIR)/usr/local/bin/fbdesk

clean:
	rm -f fbdesk sim tests/test_input tests/test_vt tests/test_calib
