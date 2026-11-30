# Makefile for nvidia-drm kernel module (Solaris SPARC)

MODULE = nvidia-drm

SRCS = nvidia-drm.c
OBJS = $(SRCS:.c=.o)

# Solaris kernel module flags
CFLAGS = -D_KERNEL -m64 -xarch=sparcv9 -xO3 -xc99=%all -xCC -Xa -xildoff \
         -xmemalign=8s -xspace -Wc,-xglobalstatic -xdebugformat=dwarf \
         -xcsi -xregs=no%float -xstrconst -W0,-xdbggen=no%usedonly \
         -Wu,-save_args -D__sun -Dsun -D__SVR4 -D__sparc -D__sparcv9 \
         -DNVRM -DNV_UNIX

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
