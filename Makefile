# fbdesk - tiny framebuffer desktop
#
#   make                  static arm64 binary (glibc): ./fbdesk
#   make musl             smaller static arm64 binary (musl, downloads libc)
#   make sim              x86 host simulator:   ./sim
#   make test             host unit tests (touch mapping + evdev parser)
#   make CROSS_COMPILE=   build for the host architecture instead of arm64

CROSS_COMPILE ?= aarch64-linux-gnu-
CC            := $(CROSS_COMPILE)gcc
HOSTCC        ?= cc

CFLAGS        ?= -Os
COMMON_CFLAGS := -std=gnu11 -Wall -Wextra -Wno-unused-parameter $(CFLAGS)
TARGET_CFLAGS := $(COMMON_CFLAGS) -ffunction-sections -fdata-sections \
                 -fno-asynchronous-unwind-tables -fno-unwind-tables \
                 -fno-ident -fno-stack-protector
TARGET_LDFLAGS := -static -no-pie -Wl,--gc-sections \
                  -Wl,--build-id=none -Wl,-z,noseparate-code -s

UI_SRC     := src/gfx.c src/sysinfo.c src/vt.c src/pty.c src/config.c src/ui.c
TARGET_SRC := $(UI_SRC) src/input.c src/fbdev.c src/calib.c src/main.c

.PHONY: all musl sim test clean install

all: fbdesk

fbdesk: $(TARGET_SRC) $(wildcard src/*.h)
	$(CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -o $@ $(TARGET_SRC)

musl:
	sh scripts/build-musl.sh

sim: $(UI_SRC) tools/sim.c $(wildcard src/*.h)
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter \
		-o $@ tools/sim.c $(UI_SRC)

test: sim
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter \
		-o tests/test_input tests/test_input.c -lm
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter \
		-o tests/test_vt tests/test_vt.c src/vt.c src/gfx.c
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter \
		-o tests/test_calib tests/test_calib.c src/fbdev.c src/input.c \
		src/gfx.c src/config.c -lm
	./tests/test_input
	./tests/test_vt
	./tests/test_calib

install: fbdesk
	install -D -m 0755 fbdesk $(DESTDIR)/usr/local/bin/fbdesk

clean:
	rm -f fbdesk sim tests/test_input tests/test_vt tests/test_calib
