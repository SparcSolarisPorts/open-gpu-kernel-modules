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

install: $(DRIVER)
	@echo "To install:"
	@echo "  sudo cp $(DRIVER) /usr/lib/xorg/modules/drivers/"
	@echo "  sudo chmod 755 /usr/lib/xorg/modules/drivers/$(DRIVER)"
	@echo ""
	@echo "Then create /etc/X11/xorg.conf with:"
	@echo '  Section "Device"'
	@echo '      Identifier "NVIDIA GPU"'
	@echo '      Driver "nvidia"'
	@echo '  EndSection'

.PHONY: all clean install
