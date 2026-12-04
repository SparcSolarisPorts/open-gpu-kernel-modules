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
 * Initialize mode.
 *
 * Registers the video-memory framebuffer as an NVKMS surface and sets the
 * mode on the boot display (dpy id from ALLOC_DEVICE's bootDpys, 0x1000 for
 * the Samsung HDMI on this machine).
 */
Bool
NVIDIAModeInit(ScrnInfoPtr pScrn, DisplayModePtr mode)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);
    int status, headStatus = -1;

    pNv->current_mode = mode;

    if (!NVIDIARegisterSurface(pNv)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "Surface registration failed\n");
        return FALSE;
    }

    status = NVIDIASetModeRequest(pNv, mode, pNv->selected_dpy, &headStatus);
    if (status != 0) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "SET_MODE failed for %dx%d on dpy 0x%08x: "
                   "status %d headStatus %d\n",
                   mode->HDisplay, mode->VDisplay, pNv->selected_dpy,
                   status, headStatus);
        return FALSE;
    }

    xf86DrvMsg(pScrn->scrnIndex, X_INFO,
               "Mode set: %dx%d on dpy 0x%08x\n",
               mode->HDisplay, mode->VDisplay, pNv->selected_dpy);

    return TRUE;
}

