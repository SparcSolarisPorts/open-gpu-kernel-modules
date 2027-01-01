# Makefile for NVIDIA X driver (Solaris SPARC)

DRIVER = nvidia_drv.so

SRCS = nvidia_driver.c nvidia_screen.c nvidia_mode.c nvidia_nvkms.c nvidia_rm.c
OBJS = $(SRCS:.c=.o)

# Compiler and flags
CC = gcc
CFLAGS = -m64 -fPIC -O2 -Wall -Wno-unused-variable \
         -I/usr/include/xorg -I/usr/include/pixman-1 \
         -I.. -I../../src/nvidia-modeset/interface \
         -I../../src/common/unix/common/inc \
         -I../../src/common/sdk/nvidia/inc \
         -I../../src/common/sdk/nvidia/inc/hw \
         -I../../src/common/inc \
         -I../../src/nvidia/arch/nvalloc/unix/include \
         -I../../src/nvidia/arch/nvalloc/common/inc \
         -I../../kernel-open/common/inc \
         -I../../kernel-open/nvidia-modeset

# Linker flags
LDFLAGS = -m64 -shared -L/usr/lib/sparcv9

all: $(DRIVER)

$(DRIVER): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS)

%.o: %.c nvidia.h nvidia_rm.h
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(DRIVER)

# Installation
XORG_DRIVER_DIR ?= /usr/lib/xorg/modules/drivers
INSTALL ?= /usr/bin/ginstall
DESTDIR ?=

install: $(DRIVER)
	$(INSTALL) -d $(DESTDIR)$(XORG_DRIVER_DIR)
	$(INSTALL) -m 0755 $(DRIVER) $(DESTDIR)$(XORG_DRIVER_DIR)/$(DRIVER)

.PHONY: all clean install
