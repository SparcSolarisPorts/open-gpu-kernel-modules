/*
 * nvidia_screen.c - Screen and framebuffer management
 */

#include "nvidia.h"
#include "fb.h"
#include "micmap.h"
#include "shadow.h"
#include <sys/mman.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

/*
 * CloseScreen wrapper
 */
static Bool
NVIDIACloseScreen(ScreenPtr pScreen)
{
    ScrnInfoPtr pScrn = xf86ScreenToScrn(pScreen);
    NVIDIAPtr pNv = NVIDIAP(pScrn);

    Bool ret;

    /* Do not leave the output asleep when X exits while blanked. */
    if (pScrn->vtSema && pNv->selected_dpy != 0)
        (void) NVIDIASetDpyDpms(pNv, pNv->selected_dpy, TRUE);

    pScrn->vtSema = FALSE;
    if (pNv->owns_display)
        NVIDIAReleaseOwnership(pNv);

    if (pNv->fb) {
        NVIDIAUnmapFramebuffer(pScrn);
    }

    shadowRemove(pScreen, pScreen->GetScreenPixmap(pScreen));
    pScreen->CloseScreen = pNv->CloseScreen;
    ret = (*pScreen->CloseScreen)(pScreen);

    free(pNv->shadow);
    pNv->shadow = NULL;
    return ret;
}

/*
 * Copy damaged rows of the shadow (word 0x00RRGGBB) into video memory as
 * bytes B,G,R,A.  The framebuffer BAR is mapped without byte swapping, so
 * swap each pixel in software and store one 32-bit word at a time.
 */
static void
NVIDIAShadowUpdate(ScreenPtr pScreen, shadowBufPtr pBuf)
{
    ScrnInfoPtr pScrn = xf86ScreenToScrn(pScreen);
    NVIDIAPtr pNv = NVIDIAP(pScrn);
    RegionPtr damage = DamageRegion(pBuf->pDamage);
    int nbox = RegionNumRects(damage);
    BoxPtr pbox = RegionRects(damage);

    if (pNv->fb == NULL || pNv->shadow == NULL)
        return;

    while (nbox--) {
        int x1 = pbox->x1, x2 = pbox->x2, y;

        for (y = pbox->y1; y < pbox->y2; y++) {
            const uint32_t *src = (const uint32_t *)
                ((const char *)pNv->shadow + (size_t)y * pNv->fb_pitch) + x1;
            volatile uint32_t *dst = (volatile uint32_t *)
                ((char *)pNv->fb + (size_t)y * pNv->fb_pitch) + x1;
            int n = x2 - x1;

            while (n-- > 0) {
                uint32_t v = *src++;

                *dst++ = (v << 24) | ((v & 0x0000FF00U) << 8) |
                         ((v >> 8) & 0x0000FF00U) | (v >> 24);
            }
        }
        pbox++;
    }
}

/* Window access into the shadow, needed by the shadow layer's API. */
static void *
NVIDIAShadowWindow(ScreenPtr pScreen, CARD32 row, CARD32 offset, int mode,
                   CARD32 *size, void *closure)
{
    NVIDIAPtr pNv = NVIDIAP(xf86ScreenToScrn(pScreen));

    *size = pNv->fb_pitch;
    return (CARD8 *)pNv->shadow + (size_t)row * pNv->fb_pitch + offset;
}

static Bool
NVIDIACreateScreenResources(ScreenPtr pScreen)
{
    NVIDIAPtr pNv = NVIDIAP(xf86ScreenToScrn(pScreen));
    Bool ret;

    pScreen->CreateScreenResources = pNv->CreateScreenResources;
    ret = (*pScreen->CreateScreenResources)(pScreen);
    pScreen->CreateScreenResources = NVIDIACreateScreenResources;
    if (!ret)
        return FALSE;

    return shadowAdd(pScreen, pScreen->GetScreenPixmap(pScreen),
                     NVIDIAShadowUpdate, NVIDIAShadowWindow, 0, NULL);
}

/*
 * ScreenInit - initialize screen
 */
Bool
NVIDIAScreenInit(ScreenPtr pScreen, int argc, char **argv)
{
    ScrnInfoPtr pScrn = xf86ScreenToScrn(pScreen);
    NVIDIAPtr pNv = NVIDIAP(pScrn);
    int ret;

    xf86DrvMsg(pScrn->scrnIndex, X_INFO, "NVIDIA ScreenInit\n");

    /* Grab display ownership */
    if (!NVIDIAGrabOwnership(pNv)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "Failed to grab ownership\n");
        return FALSE;
    }

    /* Set up framebuffer */
    pNv->fb_width = pScrn->virtualX;
    pNv->fb_height = pScrn->virtualY;
    pNv->fb_pitch = ((pNv->fb_width * 4) + 255) & ~255;  /* 256-byte aligned */
    pNv->fb_size = pNv->fb_pitch * pNv->fb_height;
    xf86DrvMsg(pScrn->scrnIndex, X_INFO,
               "FB diag: virtual %dx%d, mode %dx%d, pitch %d bytes (%d px), "
               "size %zu, bpp %d depth %d\n",
               pScrn->virtualX, pScrn->virtualY,
               pScrn->currentMode ? pScrn->currentMode->HDisplay : -1,
               pScrn->currentMode ? pScrn->currentMode->VDisplay : -1,
               pNv->fb_pitch, pNv->fb_pitch / 4, (size_t)pNv->fb_size,
               pScrn->bitsPerPixel, pScrn->depth);

    /* Allocate framebuffer memory */
    if (!NVIDIAMapFramebuffer(pScrn)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "Failed to map framebuffer\n");
        return FALSE;
    }

    /* Clear framebuffer to black */
    memset(pNv->fb, 0, pNv->fb_size);

    /* Save current mode */
    NVIDIAModeSave(pScrn);

    /* Set up mipointer */
    miClearVisualTypes();
    if (!miSetVisualTypesAndMasks(pScrn->depth,
                          miGetDefaultVisualMask(pScrn->depth),
                          pScrn->rgbBits, TrueColor,
                          pScrn->mask.red, pScrn->mask.green,
                          pScrn->mask.blue)) {
        return FALSE;
    }

    if (!miSetPixmapDepths()) {
        return FALSE;
    }

    /*
     * X draws into ordinary memory in the standard X8R8G8B8 layout; the
     * shadow layer copies damaged areas to video memory (byte-swapped).
     */
    pNv->shadow = calloc(1, pNv->fb_size);
    if (pNv->shadow == NULL) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "Shadow buffer allocation failed\n");
        return FALSE;
    }

    /* Initialize framebuffer */
    ret = fbScreenInit(pScreen, pNv->shadow, pScrn->virtualX, pScrn->virtualY,
                       pScrn->xDpi, pScrn->yDpi, pNv->fb_pitch / 4,
                       pScrn->bitsPerPixel);
    if (!ret) {
        return FALSE;
    }

    if (pScrn->bitsPerPixel > 8) {
        fbPictureInit(pScreen, 0, 0);
    }

    if (!shadowSetup(pScreen)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "shadowSetup failed\n");
        return FALSE;
    }
    /* The screen pixmap does not exist yet; attach the shadow once it does. */
    pNv->CreateScreenResources = pScreen->CreateScreenResources;
    pScreen->CreateScreenResources = NVIDIACreateScreenResources;

    xf86SetBlackWhitePixels(pScreen);

    /* Initialize backing store */
    xf86SetBackingStore(pScreen);

    /* Initialize software cursor */
    miDCInitialize(pScreen, xf86GetPointerScreenFuncs());

    /*
     * Install RandR 1.2 CRTC/output support. xf86DPMSSet is Xorg's generic
     * dispatcher: it invokes NVIDIAOutputFuncs.dpms for this output rather
     * than a driver-specific screen-wide DPMS callback.
     */
    if (!xf86CrtcScreenInit(pScreen)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "xf86CrtcScreenInit failed\n");
        goto fail_randr;
    }
    xf86DPMSInit(pScreen, xf86DPMSSet, 0);

    pScrn->vtSema = TRUE;
    if (!xf86SetDesiredModes(pScrn)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "RandR initial mode set failed\n");
        goto fail_randr;
    }

    /* Initialize colormap */
    if (!miCreateDefColormap(pScreen)) {
        goto fail_randr;
    }

    /* Wrap CloseScreen */
    pNv->CloseScreen = pScreen->CloseScreen;
    pScreen->CloseScreen = NVIDIACloseScreen;

    xf86DrvMsg(pScrn->scrnIndex, X_INFO, "Screen initialized: %dx%d @ %dbpp\n",
               pScrn->virtualX, pScrn->virtualY, pScrn->bitsPerPixel);

    return TRUE;

fail_randr:
    pScrn->vtSema = FALSE;
    if (pNv->owns_display)
        NVIDIAReleaseOwnership(pNv);
    if (pNv->fb != NULL)
        NVIDIAUnmapFramebuffer(pScrn);
    free(pNv->shadow);
    pNv->shadow = NULL;
    return FALSE;
}

/*
 * Map framebuffer
 */
Bool
NVIDIAMapFramebuffer(ScrnInfoPtr pScrn)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);

    /* Scanout surfaces must live in video memory (NVKMS requires it). */
    memset(&pNv->rmfb, 0, sizeof(pNv->rmfb));
    if (NVRmFbCreate(&pNv->rmfb, pNv->fb_size) != 0) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "Video memory framebuffer allocation failed: %s\n",
                   pNv->rmfb.err);
        pNv->fb = NULL;
        return FALSE;
    }

    pNv->fb = pNv->rmfb.map;

    xf86DrvMsg(pScrn->scrnIndex, X_INFO,
               "Mapped video memory framebuffer: %zu bytes at %p "
               "(allocated %zu)\n",
               pNv->fb_size, pNv->fb, pNv->rmfb.size);

    return TRUE;
}

/*
 * Unmap framebuffer
 */
void
NVIDIAUnmapFramebuffer(ScrnInfoPtr pScrn)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);

    /* The surface refers to the buffer, so drop it first. */
    NVIDIAUnregisterSurface(pNv);

    if (pNv->rmfb.active) {
        NVRmFbDestroy(&pNv->rmfb);
    }
    pNv->fb = NULL;
}
