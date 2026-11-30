# Makefile for nvidia-drm kernel module (Solaris SPARC)

MODULE = nvidia-drm

SRCS = nvidia-drm.c
OBJS = $(SRCS:.c=.o)

# Use GCC
CC = gcc

# Solaris kernel module flags for GCC
CFLAGS = -D_KERNEL -m64 -mcpu=ultrasparc3 -O2 -fno-strict-aliasing \
         -fno-common -fno-builtin -nostdinc -D__sun -Dsun -D__SVR4 \
         -D__sparc -D__sparcv9 -DNVRM -DNV_UNIX -D_SYSCALL32 \
         -Wno-incompatible-pointer-types -mno-fpu -ffixed-g4

# Include paths
INCLUDES = -I. -I.. -I/usr/include

# Module output
KMOD = $(MODULE).kmod

all: $(KMOD)

$(KMOD): $(OBJS)
	ld -dy -r -o $@ $(OBJS)

%.o: %.c
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -f $(OBJS) $(KMOD)

install: $(KMOD)
	@echo "To install:"
	@echo "  sudo cp $(KMOD) /kernel/drv/sparcv9/$(MODULE)"
	@echo "  sudo cp $(MODULE).conf /kernel/drv/$(MODULE).conf"
	@echo "  sudo add_drv $(MODULE)"

.PHONY: all clean install
