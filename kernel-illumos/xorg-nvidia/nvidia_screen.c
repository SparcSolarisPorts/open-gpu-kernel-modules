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

    /* TEMP diagnostic: NV_LANE_TEST=1 shows which byte lane drives which colour */
    if (getenv("NV_LANE_TEST")) {
        volatile uint32_t *w = (volatile uint32_t *)pNv->fb;
        int lane;
        size_t i, y, npix = pNv->fb_size / 4;
        size_t ppr = pNv->fb_pitch / 4;
        size_t rows = pNv->fb_size / pNv->fb_pitch;

        for (lane = 0; lane < 4; lane++) {
            unsigned char tmp[4] = { 0, 0, 0, 0 };
            uint32_t val;
            time_t t0 = time(NULL);

            tmp[lane] = 0xff;
            memcpy(&val, tmp, 4);   /* memory byte `lane` = 0xff, any endianness */
            for (i = 0; i < npix; i++)
                w[i] = val;
            xf86DrvMsg(pScrn->scrnIndex, X_INFO,
                       "LANE TEST: byte %d of each pixel = 0xff (fill took %ld s, holding 10 s)\n",
                       lane, (long)(time(NULL) - t0));
            sleep(10);
        }

        /* Stride test: even rows white, odd rows black. A wrong stride shears this. */
        for (y = 0; y < rows; y++)
            for (i = 0; i < ppr; i++)
                w[y * ppr + i] = (y & 1) ? 0x00000000 : 0xffffffff;
        xf86DrvMsg(pScrn->scrnIndex, X_INFO,
                   "LANE TEST: stride stage, alternating white/black rows (pitch %d, %lu rows), holding 10 s\n",
                   (int)pNv->fb_pitch, (unsigned long)rows);
        sleep(10);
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
