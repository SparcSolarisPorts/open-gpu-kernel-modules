/*
 * nvidia_screen.c - Screen and framebuffer management
 */

#include "nvidia.h"
#include "fb.h"
#include "micmap.h"
#include "shadow.h"
#include <sys/mman.h>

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

    /* Set up mipointer */
    miClearVisualTypes();
    if (!miSetVisualTypes(pScrn->depth, miGetDefaultVisualMask(pScrn->depth),
                          pScrn->rgbBits, pScrn->defaultVisual)) {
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

    /* Allocate framebuffer in system memory for now */
    pNv->fb = mmap(NULL, pNv->fb_size, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANON, -1, 0);

    if (pNv->fb == MAP_FAILED) {
        pNv->fb = NULL;
        return FALSE;
    }

    xf86DrvMsg(pScrn->scrnIndex, X_INFO,
               "Mapped framebuffer: %zu bytes at %p\n",
               pNv->fb_size, pNv->fb);

    return TRUE;
}

/*
 * Unmap framebuffer
 */
void
NVIDIAUnmapFramebuffer(ScrnInfoPtr pScrn)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);

    if (pNv->fb) {
        munmap(pNv->fb, pNv->fb_size);
        pNv->fb = NULL;
    }
}
