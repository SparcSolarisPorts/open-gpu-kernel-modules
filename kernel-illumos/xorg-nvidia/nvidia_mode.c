/*
 * nvidia_mode.c - Mode setting via NVKMS
 */

#include "nvidia.h"
#include <string.h>
#include <sys/ioctl.h>

/* Same ioctl wrapper as in nvidia_nvkms.c */
#define NVKP_IOWR \
    (0xc0000000U | ((unsigned int)sizeof(struct NvKmsIoctlParams) << 16) | \
     ((unsigned int)NVKMS_IOCTL_MAGIC << 8) | (unsigned int)NVKMS_IOCTL_CMD)

static int
nvkms_call(int fd, NvU32 cmd, void *params, size_t size)
{
    struct NvKmsIoctlParams p;

    memset(&p, 0, sizeof(p));
    p.cmd = cmd;
    p.size = (NvU32)size;
    p.address = (NvU64)(NvUPtr)params;

    return ioctl(fd, (int)NVKP_IOWR, &p);
}

/*
 * Save current mode (stub for now)
 */
void
NVIDIAModeSave(ScrnInfoPtr pScrn)
{
    /* Not implemented yet - would save current mode for restoration */
}

/*
 * Restore saved mode
 */
void
NVIDIAModeRestore(ScrnInfoPtr pScrn)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);

    /* Release ownership to restore console */
    NVIDIAReleaseOwnership(pNv);
}

/*
 * Register framebuffer surface with NVKMS
 */
static NvKmsSurfaceHandle
NVIDIARegisterSurface(ScrnInfoPtr pScrn)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);
    struct NvKmsRegisterSurfaceParams reg;

    memset(&reg, 0, sizeof(reg));
    reg.request.deviceHandle = pNv->device_handle;
    reg.request.useFd = NV_FALSE;
    reg.request.noDisplayHardwareAccess = NV_TRUE;

    /* System memory buffer */
    reg.request.planes[0].pitch = pNv->fb_pitch;
    reg.request.planes[0].rmObjectSizeInBytes = pNv->fb_size;
    reg.request.planes[0].u.sysAddr = (NvU64)(NvUPtr)pNv->fb;

    /* Format and layout */
    reg.request.format = NvKmsSurfaceMemoryFormatA8R8G8B8;
    reg.request.layout = NvKmsSurfaceMemoryLayoutPitch;
    reg.request.widthInPixels = pNv->fb_width;
    reg.request.heightInPixels = pNv->fb_height;

    if (nvkms_call(pNv->fd, NVKMS_IOCTL_REGISTER_SURFACE, &reg,
                   sizeof(reg)) != 0) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "Failed to register surface (ioctl failed)\n");
        return 0;
    }

    if (reg.reply.surfaceHandle == 0) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "Failed to register surface (handle=0, status=0x%x)\n",
                   (unsigned)reg.reply.status);
        return 0;
    }

    xf86DrvMsg(pScrn->scrnIndex, X_INFO,
               "Registered surface: handle=0x%x, %dx%d, pitch=%d\n",
               (unsigned)reg.reply.surfaceHandle,
               pNv->fb_width, pNv->fb_height, pNv->fb_pitch);

    return reg.reply.surfaceHandle;
}

/*
 * Initialize mode
 */
Bool
NVIDIAModeInit(ScrnInfoPtr pScrn, DisplayModePtr mode)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);
    struct NvKmsSetModeParams set_mode;
    NvKmsSurfaceHandle surface;

    xf86DrvMsg(pScrn->scrnIndex, X_INFO,
               "Setting mode: %dx%d\n", mode->HDisplay, mode->VDisplay);

    /* Store current mode */
    pNv->current_mode = mode;

    /* Register framebuffer surface */
    surface = NVIDIARegisterSurface(pScrn);
    if (surface == 0) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "Failed to register surface\n");
        return FALSE;
    }

    /* Set mode */
    memset(&set_mode, 0, sizeof(set_mode));
    set_mode.request.deviceHandle = pNv->device_handle;
    set_mode.request.requestedDispsBitMask = 1;  /* disp 0 */

    set_mode.request.disp[0].requestedHeadsBitMask = 1;  /* head 0 */

    /* Use boot display */
    set_mode.request.disp[0].head[0].dpyIdList = nvNvU32ToDpyIdList(pNv->boot_dpys);

    /* Keep current mode - this is just a flip to our framebuffer */
    /* For a full mode set, we'd fill in mode.timings here */

    /* Flip to our surface */
    set_mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].surface.handle[0] = surface;
    set_mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].surface.format =
        NvKmsSurfaceMemoryFormatA8R8G8B8;
    set_mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].surface.layout =
        NvKmsSurfaceMemoryLayoutPitch;

    set_mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].sizeIn.width = pNv->fb_width;
    set_mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].sizeIn.height = pNv->fb_height;
    set_mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].sizeOut.width = pNv->fb_width;
    set_mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].sizeOut.height = pNv->fb_height;

    set_mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].compositionParams.compMode =
        NVKMS_COMPOSITION_BLENDING_MODE_OPAQUE;

    if (nvkms_call(pNv->fd, NVKMS_IOCTL_SET_MODE, &set_mode,
                   sizeof(set_mode)) != 0) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "SET_MODE ioctl failed\n");
        return FALSE;
    }

    if (set_mode.reply.status != NVKMS_SET_MODE_STATUS_SUCCESS) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "SET_MODE failed: status=%d\n", set_mode.reply.status);
        return FALSE;
    }

    xf86DrvMsg(pScrn->scrnIndex, X_INFO, "Mode set successfully!\n");

    return TRUE;
}

