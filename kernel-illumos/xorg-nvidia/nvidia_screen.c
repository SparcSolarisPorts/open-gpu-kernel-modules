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

    if (pNv->fb) {
        NVIDIAUnmapFramebuffer(pScrn);
    }

    pScrn->vtSema = FALSE;
    pScreen->CloseScreen = pNv->CloseScreen;
    return (*pScreen->CloseScreen)(pScreen);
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

    /* Set initial mode */
    if (!NVIDIAModeInit(pScrn, pScrn->currentMode)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "Mode init failed\n");
        return FALSE;
    }

    /* DIAG: stride test pattern, independent of X drawing. Remove after use. */
    {
        extern unsigned int sleep(unsigned int);
        uint32_t *px = (uint32_t *)pNv->fb;
        int x, y, ppr = pNv->fb_pitch / 4;

        for (y = 0; y < pNv->fb_height; y++) {
            for (x = 0; x < pNv->fb_width; x++) {
                uint32_t c = 0xff000000;
                if (y % 64 == 0) c = 0xffff0000;
                if (x == 0) c = 0xffffffff;
                if (x == 640) c = 0xff00ff00;
                if (x == pNv->fb_width - 1) c = 0xff0000ff;
                px[(size_t)y * ppr + x] = c;
            }
        }
        xf86DrvMsg(pScrn->scrnIndex, X_INFO,
                   "DIAG: stride test pattern written (%d px/row), pausing 600s\n", ppr);
        sleep(600);
    }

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

    /* Initialize framebuffer */
    ret = fbScreenInit(pScreen, pNv->fb, pScrn->virtualX, pScrn->virtualY,
                       pScrn->xDpi, pScrn->yDpi, pNv->fb_pitch / 4,
                       pScrn->bitsPerPixel);
    if (!ret) {
        return FALSE;
    }

    if (pScrn->bitsPerPixel > 8) {
        fbPictureInit(pScreen, 0, 0);
    }

    xf86SetBlackWhitePixels(pScreen);

    /* Initialize backing store */
    xf86SetBackingStore(pScreen);

    /* Initialize software cursor */
    miDCInitialize(pScreen, xf86GetPointerScreenFuncs());

    /* Initialize colormap */
    if (!miCreateDefColormap(pScreen)) {
        return FALSE;
    }

    /* Wrap CloseScreen */
    pNv->CloseScreen = pScreen->CloseScreen;
    pScreen->CloseScreen = NVIDIACloseScreen;

    pScrn->vtSema = TRUE;

    xf86DrvMsg(pScrn->scrnIndex, X_INFO, "Screen initialized: %dx%d @ %dbpp\n",
               pScrn->virtualX, pScrn->virtualY, pScrn->bitsPerPixel);

    return TRUE;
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
