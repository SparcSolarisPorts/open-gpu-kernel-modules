/*
 * nvidia.h - NVIDIA X driver for Solaris SPARC
 *
 * This driver talks directly to /dev/nvidia-modeset (NVKMS) to drive
 * the display, bypassing DRM/KMS.
 */

#ifndef _NVIDIA_H_
#define _NVIDIA_H_

#include "xorg-server.h"
#include "xf86.h"
#include "xf86str.h"
#include "xf86Crtc.h"

#include <nvtypes.h>
#include "nvkms-api.h"
#include "nvkms-ioctl.h"
#include "nvidia_rm.h"

/* Driver name */
#define NVIDIA_DRIVER_NAME "nvidia"
#define NVIDIA_NAME        "NVIDIA"
#define NVIDIA_VERSION     1000

/* Private data structures */
typedef struct {
    /* Device handles */
    int fd;                          /* /dev/nvidia-modeset fd */
    int gpu_fd;                      /* /dev/nvidia0 fd */

    /* NVKMS handles */
    NvKmsDeviceHandle device_handle;
    NvKmsDispHandle disp_handle;

    /* Display info */
    int num_heads;
    int num_connectors;
    NvU32 boot_dpys;
    NvU32 selected_dpy;              /* dpy id SET_MODE drives */
    NvKmsConnectorHandle connectors[NVKMS_MAX_CONNECTORS_PER_DISP];

    /* Framebuffer */
    void *fb;                        /* scanout (video memory) mapping */
    void *shadow;                    /* system-memory buffer X draws into */
    size_t fb_size;
    int fb_width;
    int fb_height;
    int fb_pitch;

    /* Video memory scanout buffer (RM client, mapping, export fd) */
    NVRmFb rmfb;
    NvKmsSurfaceHandle surface_handle;
    Bool owns_display;               /* GRAB_OWNERSHIP succeeded */

    /* Current mode and RandR 1.2 objects */
    DisplayModePtr current_mode;
    xf86CrtcPtr crtc;
    xf86OutputPtr output;

    /* Options */
    OptionInfoPtr options;

    /* Close screen hook */
    CloseScreenProcPtr CloseScreen;
    CreateScreenResourcesProcPtr CreateScreenResources;

} NVIDIARec, *NVIDIAPtr;

#define NVIDIAP(p) ((NVIDIAPtr)((p)->driverPrivate))

/* Function prototypes */

/* nvidia_driver.c */
Bool NVIDIAPreInit(ScrnInfoPtr pScrn, int flags);
Bool NVIDIAScreenInit(ScreenPtr pScreen, int argc, char **argv);
Bool NVIDIASwitchMode(ScrnInfoPtr pScrn, DisplayModePtr mode);
void NVIDIAAdjustFrame(ScrnInfoPtr pScrn, int x, int y);
Bool NVIDIAEnterVT(ScrnInfoPtr pScrn);
void NVIDIALeaveVT(ScrnInfoPtr pScrn);
void NVIDIAFreeScreen(ScrnInfoPtr pScrn);
ModeStatus NVIDIAValidMode(ScrnInfoPtr pScrn, DisplayModePtr mode, Bool verbose, int flags);

/* nvidia_screen.c */
Bool NVIDIAMapFramebuffer(ScrnInfoPtr pScrn);
void NVIDIAUnmapFramebuffer(ScrnInfoPtr pScrn);

/* nvidia_mode.c */
Bool NVIDIAModeInit(ScrnInfoPtr pScrn, DisplayModePtr mode);
Bool NVIDIARandRPreInit(ScrnInfoPtr pScrn);
void NVIDIAModeSave(ScrnInfoPtr pScrn);
void NVIDIAModeRestore(ScrnInfoPtr pScrn);

/* nvidia_nvkms.c */
Bool NVIDIAOpenNVKMS(NVIDIAPtr pNv);
void NVIDIACloseNVKMS(NVIDIAPtr pNv);
Bool NVIDIAAllocDevice(NVIDIAPtr pNv);
Bool NVIDIAQueryDisp(NVIDIAPtr pNv);
/* Logs every connector/dpy and picks pNv->selected_dpy (wanted 0 = boot dpy). */
void NVIDIAEnumerateDpys(NVIDIAPtr pNv, int scrnIndex, NvU32 wanted);
/* Sets DPMS on one RandR output's NVKMS display id. */
Bool NVIDIASetDpyDpms(NVIDIAPtr pNv, NvU32 dpyId, Bool on);
Bool NVIDIAGrabOwnership(NVIDIAPtr pNv);
void NVIDIAReleaseOwnership(NVIDIAPtr pNv);
Bool NVIDIARegisterSurface(NVIDIAPtr pNv);
void NVIDIAUnregisterSurface(NVIDIAPtr pNv);
/* Returns NVKMS set-mode status as an int; 0 is success, -1 is an ioctl failure. */
int  NVIDIASetModeRequest(NVIDIAPtr pNv, DisplayModePtr mode, NvU32 dpyId,
                          int *headStatus);

#endif /* _NVIDIA_H_ */
