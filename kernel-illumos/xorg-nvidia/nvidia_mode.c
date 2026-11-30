/*
 * nvidia_mode.c - Mode setting via NVKMS
 */

#include "nvidia.h"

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
 * Initialize mode
 *
 * For now this is a stub - in a full implementation, this would:
 * 1. Register the framebuffer surface with NVKMS
 * 2. Call NVKMS_IOCTL_SET_MODE to actually set the mode
 * 3. Configure the display pipeline
 */
Bool
NVIDIAModeInit(ScrnInfoPtr pScrn, DisplayModePtr mode)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);

    xf86DrvMsg(pScrn->scrnIndex, X_INFO,
               "Setting mode: %dx%d\n", mode->HDisplay, mode->VDisplay);

    /* Store current mode */
    pNv->current_mode = mode;

    /*
     * TODO: Full implementation would:
     *
     * 1. Register surface:
     *    struct NvKmsRegisterSurfaceParams reg;
     *    reg.request.planes[0].u.sysAddr = (NvU64)pNv->fb;
     *    reg.request.widthInPixels = pNv->fb_width;
     *    reg.request.heightInPixels = pNv->fb_height;
     *    ... call NVKMS_IOCTL_REGISTER_SURFACE
     *
     * 2. Set mode:
     *    struct NvKmsSetModeParams set_mode;
     *    set_mode.request.disp[0].head[0].dpyIdList = pNv->boot_dpys;
     *    set_mode.request.disp[0].head[0].flip.layer[0].surface.handle = ...;
     *    ... call NVKMS_IOCTL_SET_MODE
     *
     * For now, we just return TRUE to allow X to start in shadowfb mode
     */

    return TRUE;
}
