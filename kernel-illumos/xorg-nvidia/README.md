# NVIDIA X Driver for Solaris SPARC

This is a minimal X.Org driver for NVIDIA GPUs on Solaris SPARC.

## Architecture

The driver talks directly to the NVKMS kernel module (`nvidia_modeset.kmod`)
to control the display, bypassing the DRM layer.

```
X11 Server
    ↓
nvidia_drv.so (this driver)
    ↓
/dev/nvidia-modeset (NVKMS ioctls)
    ↓
nvidia_modeset.kmod
    ↓
nvidia.kmod → GPU Hardware
```

## Status

**Current State:**
- ✅ Probes and detects NVIDIA GPU
- ✅ Opens /dev/nvidia-modeset and /dev/nvidia0
- ✅ Allocates NVKMS device
- ✅ Queries display info
- ✅ Grabs/releases display ownership
- ✅ Allocates framebuffer
- ✅ Initializes X screen (shadowfb mode)
- ⚠️ Mode setting stub (needs NVKMS SET_MODE implementation)

**What Works:**
- X11 server should start
- Software rendering (no hardware acceleration yet)
- Framebuffer is allocated in system memory

**What's Missing:**
- Actual NVKMS SET_MODE ioctl implementation
- Surface registration with NVKMS
- Hardware cursor
- 2D acceleration

## Building

```bash
cd kernel-illumos/xorg-nvidia
gmake
```

This produces `nvidia_drv.so`.

## Installation

```bash
sudo gmake install
```

This installs `nvidia_drv.so` in `/usr/lib/xorg/modules/drivers` by default.
Set `XORG_DRIVER_DIR` to use a different Xorg module directory.

## Configuration

Create `/etc/X11/xorg.conf`:

```
Section "Device"
    Identifier  "NVIDIA GPU"
    Driver      "nvidia"
EndSection

Section "Screen"
    Identifier "Screen0"
    Device     "NVIDIA GPU"
    DefaultDepth 24
EndSection
```

See `xorg.conf.sample` for a complete example.

## Testing

```bash
# Make sure nvidia modules are loaded
sudo modload /path/to/nvidia.kmod
sudo modload /path/to/nvidia_modeset.kmod

# Start X
startx
```

Check `/var/log/Xorg.0.log` for errors.

## Next Steps

To complete hardware acceleration:

1. **Implement mode setting** in `nvidia_mode.c`:
   - Register surface with NVKMS_IOCTL_REGISTER_SURFACE
   - Set mode with NVKMS_IOCTL_SET_MODE
   - Actually display the framebuffer on screen

2. **Add hardware cursor** support

3. **Add 2D acceleration** using EXA or similar

4. **Mesa integration** for OpenGL/Vulkan

## Files

- `nvidia.h` - Common header, data structures
- `nvidia_driver.c` - Main driver entry points, probe/init
- `nvidia_screen.c` - Screen initialization, framebuffer
- `nvidia_mode.c` - Mode setting (stub)
- `nvidia_nvkms.c` - NVKMS ioctl wrappers
- `Makefile` - Build system
- `xorg.conf.sample` - Example X configuration

## See Also

- `../nvidia-drm/` - DRM kernel module (alternative approach)
- `nvkmsprobe.c` - NVKMS test client
- `nvgrab.c` - Display ownership test
