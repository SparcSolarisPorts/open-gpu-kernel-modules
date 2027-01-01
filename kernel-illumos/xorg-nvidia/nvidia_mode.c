/*
 * nvidia_mode.c - Mode setting via NVKMS
 */

#include "nvidia.h"
#include <X11/extensions/dpmsconst.h>
#include <stdlib.h>
#include <stdio.h>

typedef struct {
    NvU32 dpy_id;
} NVIDIAOutputPrivateRec, *NVIDIAOutputPrivatePtr;

static void
NVIDIACrtcDpms(xf86CrtcPtr crtc, int mode)
{
    /* Sink power is controlled by NVIDIAOutputDpms(). */
}

static Bool
NVIDIACrtcModeFixup(xf86CrtcPtr crtc, DisplayModePtr mode,
                    DisplayModePtr adjusted_mode)
{
    return NVIDIAValidMode(crtc->scrn, mode, TRUE, 0) == MODE_OK;
}

static void
NVIDIACrtcPrepare(xf86CrtcPtr crtc)
{
}

static void
NVIDIACrtcModeSet(xf86CrtcPtr crtc, DisplayModePtr mode,
                  DisplayModePtr adjusted_mode, int x, int y)
{
    if (!NVIDIAModeInit(crtc->scrn, adjusted_mode))
        xf86DrvMsg(crtc->scrn->scrnIndex, X_ERROR,
                   "RandR CRTC mode set failed for %dx%d\n",
                   adjusted_mode->HDisplay, adjusted_mode->VDisplay);
}

static Bool
NVIDIACrtcSetModeMajor(xf86CrtcPtr crtc, DisplayModePtr mode,
                       Rotation rotation, int x, int y)
{
    if (rotation != RR_Rotate_0 || x != 0 || y != 0)
        return FALSE;

    return NVIDIAModeInit(crtc->scrn, mode);
}

static void
NVIDIACrtcCommit(xf86CrtcPtr crtc)
{
}

static void
NVIDIACrtcDestroy(xf86CrtcPtr crtc)
{
}

static const xf86CrtcFuncsRec NVIDIACrtcFuncs = {
    .dpms = NVIDIACrtcDpms,
    .mode_fixup = NVIDIACrtcModeFixup,
    .prepare = NVIDIACrtcPrepare,
    .mode_set = NVIDIACrtcModeSet,
    .set_mode_major = NVIDIACrtcSetModeMajor,
    .commit = NVIDIACrtcCommit,
    .destroy = NVIDIACrtcDestroy,
};

static void
NVIDIAOutputDpms(xf86OutputPtr output, int mode)
{
    NVIDIAPtr pNv = NVIDIAP(output->scrn);
    NVIDIAOutputPrivatePtr priv = output->driver_private;

    if (!output->scrn->vtSema || priv == NULL)
        return;

    (void) NVIDIASetDpyDpms(pNv, priv->dpy_id, mode == DPMSModeOn);
}

static ModeStatus
NVIDIAOutputModeValid(xf86OutputPtr output, DisplayModePtr mode)
{
    return NVIDIAValidMode(output->scrn, mode, TRUE, 0);
}

static xf86OutputStatus
NVIDIAOutputDetect(xf86OutputPtr output)
{
    return XF86OutputStatusConnected;
}

static DisplayModePtr
NVIDIAOutputGetModes(xf86OutputPtr output)
{
    DisplayModePtr mode = output->scrn->currentMode;

    /*
     * pScrn->modes is a circular legacy mode ring after xf86ValidateModes().
     * xf86DuplicateModes() expects a NULL-terminated list, so passing the ring
     * never terminates and eventually makes Xorg report "Out of memory".
     * This driver has one fixed scanout surface and one CRTC; advertise the
     * mode already selected by the legacy validation pass.
     */
    if (mode == NULL)
        return NULL;

    return xf86DuplicateMode(mode);
}

static void
NVIDIAOutputDestroy(xf86OutputPtr output)
{
    free(output->driver_private);
    output->driver_private = NULL;
}

static const xf86OutputFuncsRec NVIDIAOutputFuncs = {
    .dpms = NVIDIAOutputDpms,
    .mode_valid = NVIDIAOutputModeValid,
    .detect = NVIDIAOutputDetect,
    .get_modes = NVIDIAOutputGetModes,
    .destroy = NVIDIAOutputDestroy,
};

static Bool
NVIDIARandRResize(ScrnInfoPtr pScrn, int width, int height)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);

    /*
     * xf86InitialConfiguration() may ask for the configured virtual size
     * before ScreenInit allocates the buffers. After allocation, reject
     * runtime growth rather than overrunning the fixed shadow/vidmem surface.
     */
    if (pNv->fb == NULL)
        return width == pScrn->virtualX && height == pScrn->virtualY;

    return width == pNv->fb_width && height == pNv->fb_height;
}

static const xf86CrtcConfigFuncsRec NVIDIACrtcConfigFuncs = {
    .resize = NVIDIARandRResize,
};

Bool
NVIDIARandRPreInit(ScrnInfoPtr pScrn)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);
    NVIDIAOutputPrivatePtr priv;
    char name[32];

    xf86CrtcConfigInit(pScrn, &NVIDIACrtcConfigFuncs);
    xf86CrtcSetSizeRange(pScrn, 320, 200, 8192, 8192);

    pNv->crtc = xf86CrtcCreate(pScrn, &NVIDIACrtcFuncs);
    if (pNv->crtc == NULL)
        return FALSE;

    snprintf(name, sizeof(name), "NVKMS-%08x",
             (unsigned)pNv->selected_dpy);
    pNv->output = xf86OutputCreate(pScrn, &NVIDIAOutputFuncs, name);
    if (pNv->output == NULL)
        goto fail;

    priv = calloc(1, sizeof(*priv));
    if (priv == NULL)
        goto fail;
    priv->dpy_id = pNv->selected_dpy;
    pNv->output->driver_private = priv;
    pNv->output->possible_crtcs = 1;
    pNv->output->possible_clones = 0;
    pNv->output->interlaceAllowed = FALSE;
    pNv->output->doubleScanAllowed = FALSE;

    if (!xf86InitialConfiguration(pScrn, TRUE)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "RandR initial configuration failed\n");
        goto fail;
    }

    /* ScreenInit allocates one fixed-size shadow and vidmem scanout surface. */
    xf86CrtcSetSizeRange(pScrn, pScrn->virtualX, pScrn->virtualY,
                         pScrn->virtualX, pScrn->virtualY);

    xf86DrvMsg(pScrn->scrnIndex, X_INFO,
               "RandR output %s maps to NVKMS dpy 0x%08x\n",
               name, (unsigned)priv->dpy_id);
    return TRUE;

fail:
    if (pNv->output != NULL) {
        xf86OutputDestroy(pNv->output);
        pNv->output = NULL;
    }
    if (pNv->crtc != NULL) {
        xf86CrtcDestroy(pNv->crtc);
        pNv->crtc = NULL;
    }
    return FALSE;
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

    if (pNv->surface_handle == 0 && !NVIDIARegisterSurface(pNv)) {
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

