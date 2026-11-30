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
 * TODO: Full implementation requires careful study of NVKMS API structures.
 * The API is complex with many nested unions and version-specific fields.
 *
 * For now, X will run with our framebuffer in software rendering mode.
 * The console will remain on the display since we don't do SET_MODE.
 *
 * To complete this:
 * 1. Study nvkms-api.h carefully for exact structure layout
 * 2. Register surface with correct union member names
 * 3. Call SET_MODE with correct flip parameters
 * 4. Handle any big-endian issues in the structures
 */
Bool
NVIDIAModeInit(ScrnInfoPtr pScrn, DisplayModePtr mode)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);

    xf86DrvMsg(pScrn->scrnIndex, X_INFO,
               "Mode setting stubbed - X will render to system memory\n");
    xf86DrvMsg(pScrn->scrnIndex, X_INFO,
               "Console will remain visible on display\n");

    /* Store current mode */
    pNv->current_mode = mode;

    /* For now, just return TRUE to allow X to start */
    return TRUE;
}

