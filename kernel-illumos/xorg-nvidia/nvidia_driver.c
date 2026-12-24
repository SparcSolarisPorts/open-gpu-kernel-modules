/*
 * nvidia_driver.c - Main X driver entry points
 */

#include "nvidia.h"
#include "xf86Module.h"
#include "xf86Pci.h"
#include <pciaccess.h>

/* Define NVIDIA PCI vendor ID locally */
#define PCI_VENDOR_NVIDIA 0x10DE

/* Driver version */
static MODULESETUPPROTO(NVIDIASetup);

/* Module data */
static XF86ModuleVersionInfo NVIDIAVersRec = {
    NVIDIA_DRIVER_NAME,
    MODULEVENDORSTRING,
    MODINFOSTRING1,
    MODINFOSTRING2,
    XORG_VERSION_CURRENT,
    1, 0, 0,
    ABI_CLASS_VIDEODRV,
    ABI_VIDEODRV_VERSION,
    MOD_CLASS_VIDEODRV,
    {0, 0, 0, 0}
};

_X_EXPORT XF86ModuleData nvidiaModuleData = {
    &NVIDIAVersRec,
    NVIDIASetup,
    NULL
};

/*
 * PCI IDs we support: any NVIDIA display-class function.  The class mask
 * keeps us off the HDMI audio function (class 0x0403) that shares the slot.
 * 0x030000 = VGA compatible controller, 0x030200 = 3D controller.
 */
static const struct pci_id_match nvidia_device_match[] = {
    { PCI_VENDOR_NVIDIA, PCI_MATCH_ANY, PCI_MATCH_ANY, PCI_MATCH_ANY,
      0x00030000, 0x00ffff00, 0 },
    { PCI_VENDOR_NVIDIA, PCI_MATCH_ANY, PCI_MATCH_ANY, PCI_MATCH_ANY,
      0x00030200, 0x00ffff00, 0 },
    { 0, 0, 0, 0, 0, 0, 0 }
};

/* Driver options */
typedef enum {
    OPTION_NOACCEL,
    OPTION_SHADOW_FB,
    OPTION_DISPLAY_ID
} NVIDIAOpts;

static const OptionInfoRec NVIDIAOptions[] = {
    { OPTION_NOACCEL,   "NoAccel",   OPTV_BOOLEAN, {0}, FALSE },
    { OPTION_SHADOW_FB, "ShadowFB",  OPTV_BOOLEAN, {0}, FALSE },
    /* Hex or decimal NVKMS dpy id to drive; the ids are logged at start-up. */
    { OPTION_DISPLAY_ID, "DisplayId", OPTV_STRING, {0}, FALSE },
    { -1,               NULL,        OPTV_NONE,    {0}, FALSE }
};

/* Forward declarations */
static Bool NVIDIAProbe(DriverPtr drv, int flags);
static Bool NVIDIAPciProbe(DriverPtr drv, int entity_num,
                           struct pci_device *dev, intptr_t match_data);
static const OptionInfoRec *NVIDIAAvailableOptions(int chipid, int busid);
static void NVIDIAIdentify(int flags);

/*
 * Driver record.  Field order (xorg 1.21): driverVersion, driverName,
 * Identify, Probe, AvailableOptions, module, refCount, driverFunc,
 * supported_devices, PciProbe, platformProbe.
 */
_X_EXPORT DriverRec NVIDIA = {
    NVIDIA_VERSION,
    NVIDIA_DRIVER_NAME,
    NVIDIAIdentify,
    NVIDIAProbe,
    NVIDIAAvailableOptions,
    NULL,                   /* module (set by xf86AddDriver) */
    0,                      /* refCount */
    NULL,                   /* driverFunc */
    nvidia_device_match,    /* supported_devices */
    NVIDIAPciProbe,         /* PciProbe */
    NULL                    /* platformProbe */
};

/*
 * Module setup
 */
static pointer
NVIDIASetup(pointer module, pointer opts, int *errmaj, int *errmin)
{
    static Bool setupDone = FALSE;

    if (!setupDone) {
        setupDone = TRUE;
        xf86AddDriver(&NVIDIA, module, HaveDriverFuncs);
        return (pointer)1;
    } else {
        if (errmaj) *errmaj = LDR_ONCEONLY;
        return NULL;
    }
}

/*
 * Identify - print driver info
 */
static void
NVIDIAIdentify(int flags)
{
    xf86Msg(X_INFO, "NVIDIA: Driver for NVIDIA GPUs (SPARC Solaris)\n");
}

/*
 * Available options
 */
static const OptionInfoRec *
NVIDIAAvailableOptions(int chipid, int busid)
{
    return NVIDIAOptions;
}

/*
 * Probe - legacy entry point.
 *
 * Screens must be bound to a PCI entity, which only PciProbe can do.  The
 * old version of this function allocated screens with no entity, so the
 * server deleted them ("Screen 0 deleted because of no matching config
 * section").  xf86CallDriverProbe() calls this only if PciProbe found
 * nothing, so claim nothing here.
 */
static Bool
NVIDIAProbe(DriverPtr drv, int flags)
{
    return FALSE;
}

/*
 * PciProbe - called once per PCI function that matches
 * nvidia_device_match and the xorg.conf Device section's BusID.
 * Same shape as xf86-video-mga / xf86-video-nouveau.
 */
static Bool
NVIDIAPciProbe(DriverPtr drv, int entity_num, struct pci_device *dev,
               intptr_t match_data)
{
    ScrnInfoPtr pScrn;

    xf86Msg(X_INFO, "NVIDIA: PciProbe %04x:%04x domain %u bus %u dev %u func %u\n",
            dev->vendor_id, dev->device_id, (unsigned)dev->domain,
            (unsigned)dev->bus, (unsigned)dev->dev, (unsigned)dev->func);

    /*
     * The server (xf86PciProbeDev) has already claimed this PCI slot and
     * created entity_num.  Do not claim it again.  xf86ConfigPciEntity
     * allocates the ScrnInfoRec and attaches it to the entity.
     */
    pScrn = xf86ConfigPciEntity(NULL, 0, entity_num, NULL, NULL, NULL, NULL,
                                NULL, NULL);
    if (pScrn == NULL) {
        xf86Msg(X_ERROR, "NVIDIA: xf86ConfigPciEntity failed\n");
        return FALSE;
    }
    xf86Msg(X_INFO, "NVIDIA: pScrn=%p scrnIndex=%d\n", (void *)pScrn,
            pScrn->scrnIndex);

    /*
     * Workaround for Oracle's Xorg 1.21.1.20 on Solaris SPARC.  After a
     * successful PciProbe, xf86PciProbeDev() does
     *     strncpy(<1024-byte global>, *(char **)((char *)dev + 0x128), 1024)
     * (found by disassembling a core: xf86PciProbeDev+0x4a4..0x4bc).  For
     * this device that pointer is NULL, so the server segfaults inside
     * strncpy.  Give it an empty string.  Only done when the slot is NULL.
     */
    {
        const char **slot = (const char **)((char *)dev + 0x128);

        xf86Msg(X_INFO, "NVIDIA: pci_device+0x128 = %p\n", (const void *)*slot);
        if (*slot == NULL)
            *slot = "";
    }

    pScrn->driverVersion = NVIDIA_VERSION;
    pScrn->driverName    = NVIDIA_DRIVER_NAME;
    pScrn->name          = NVIDIA_NAME;
    pScrn->chipset       = "NVIDIA GPU";
    pScrn->Probe         = NVIDIAProbe;
    pScrn->PreInit       = NVIDIAPreInit;
    pScrn->ScreenInit    = NVIDIAScreenInit;
    pScrn->SwitchMode    = NVIDIASwitchMode;
    pScrn->AdjustFrame   = NVIDIAAdjustFrame;
    pScrn->EnterVT       = NVIDIAEnterVT;
    pScrn->LeaveVT       = NVIDIALeaveVT;
    pScrn->FreeScreen    = NVIDIAFreeScreen;
    pScrn->ValidMode     = NVIDIAValidMode;

    xf86Msg(X_INFO, "NVIDIA: GPU probe successful (entity %d)\n", entity_num);
    return TRUE;
}

/*
 * PreInit - setup before server reset
 */
Bool
NVIDIAPreInit(ScrnInfoPtr pScrn, int flags)
{
    NVIDIAPtr pNv;

    xf86DrvMsg(pScrn->scrnIndex, X_INFO, "NVIDIA PreInit\n");

    /* Allocate private data */
    if (!pScrn->driverPrivate) {
        pNv = calloc(1, sizeof(NVIDIARec));
        if (!pNv)
            return FALSE;
        pScrn->driverPrivate = pNv;
    } else {
        pNv = NVIDIAP(pScrn);
    }

    /* Open NVKMS */
    if (!NVIDIAOpenNVKMS(pNv)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "Failed to open NVKMS\n");
        return FALSE;
    }

    /* Allocate NVKMS device */
    if (!NVIDIAAllocDevice(pNv)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "Failed to allocate NVKMS device\n");
        NVIDIACloseNVKMS(pNv);
        return FALSE;
    }

    /* Query display info */
    if (!NVIDIAQueryDisp(pNv)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "Failed to query display\n");
        NVIDIACloseNVKMS(pNv);
        return FALSE;
    }

    xf86DrvMsg(pScrn->scrnIndex, X_INFO, "Found %d heads, %d connectors\n",
               pNv->num_heads, pNv->num_connectors);

    /* xf86SetGamma() and xf86ValidateModes() both dereference this */
    pScrn->monitor = pScrn->confScreen->monitor;

    /* Set depth and bpp */
    if (!xf86SetDepthBpp(pScrn, 24, 24, 32, Support32bppFb)) {
        return FALSE;
    }
    xf86PrintDepthBpp(pScrn);

    /*
     * xorg.conf options, then list the displays and pick the one to drive.
     * This has to follow xf86SetDepthBpp(): xf86CollectOptions() reads
     * pScrn->display, which that call sets.  Before it the pointer is NULL
     * and the server segfaults inside xf86CollectOptions.
     */
    {
        const char *idStr;
        NvU32 wanted = 0;

        xf86CollectOptions(pScrn, NULL);
        pNv->options = malloc(sizeof(NVIDIAOptions));
        if (pNv->options != NULL) {
            memcpy(pNv->options, NVIDIAOptions, sizeof(NVIDIAOptions));
            xf86ProcessOptions(pScrn->scrnIndex, pScrn->options, pNv->options);
            idStr = xf86GetOptValString(pNv->options, OPTION_DISPLAY_ID);
            if (idStr != NULL) {
                char *end = NULL;
                unsigned long v = strtoul(idStr, &end, 0);

                if (end == idStr || *end != '\0' || v == 0) {
                    xf86DrvMsg(pScrn->scrnIndex, X_WARNING,
                               "Ignoring bad Option \"DisplayId\" \"%s\"\n",
                               idStr);
                } else {
                    wanted = (NvU32)v;
                }
            }
        }
        NVIDIAEnumerateDpys(pNv, pScrn->scrnIndex, wanted);
    }

    /* TrueColor channel layout and default visual */
    {
        /*
         * Standard X8R8G8B8 layout (word 0x00RRGGBB), the one cairo, pixman
         * and Xrender clients expect.  X draws into a shadow buffer in this
         * layout; NVIDIAShadowUpdate() byte-swaps it into the B,G,R,A byte
         * order the display engine scans out.
         */
        rgb weight = { 8, 8, 8 };
        rgb mask = { 0x00FF0000, 0x0000FF00, 0x000000FF };
        if (!xf86SetWeight(pScrn, weight, mask))
            return FALSE;
    }
    if (!xf86SetDefaultVisual(pScrn, -1)) {
        return FALSE;
    }

    /* Set gamma */
    {
        Gamma gamma = { 0.0, 0.0, 0.0 };
        if (!xf86SetGamma(pScrn, gamma)) {
            return FALSE;
        }
    }

    /*
     * Mode list.  There is no CRTC layer yet, so validate against the
     * xorg.conf Monitor and Screen sections with the legacy helper.
     */
    {
        ClockRangePtr clockRanges;
        int nModes;

        /* Diagnostic: which scrnInfoRec field does xf86ValidateModes reject? */
        xf86DrvMsg(pScrn->scrnIndex, X_INFO,
                   "PreInit diag: name=%s monitor=%p display=%p "
                   "confScreen=%p modes=%p\n",
                   pScrn->name ? pScrn->name : "(null)",
                   (void *)pScrn->monitor, (void *)pScrn->display,
                   (void *)pScrn->confScreen,
                   pScrn->monitor ? (void *)pScrn->monitor->Modes : NULL);
        xf86DrvMsg(pScrn->scrnIndex, X_INFO,
                   "PreInit diag: depth=%d bpp=%d display->depth=%d "
                   "display->modes=%p hsync=%d vrefresh=%d numClocks=%d\n",
                   pScrn->depth, pScrn->bitsPerPixel,
                   pScrn->display ? pScrn->display->depth : -1,
                   pScrn->display ? (void *)pScrn->display->modes : NULL,
                   pScrn->monitor ? pScrn->monitor->nHsync : -1,
                   pScrn->monitor ? pScrn->monitor->nVrefresh : -1,
                   pScrn->numClocks);

        clockRanges = xnfcalloc(sizeof(ClockRange), 1);
        clockRanges->next = NULL;
        clockRanges->minClock = 25000;
        clockRanges->maxClock = 600000;
        clockRanges->clockIndex = -1;
        clockRanges->interlaceAllowed = FALSE;
        clockRanges->doubleScanAllowed = FALSE;
        /*
         * The display engine has a programmable pixel clock, not a fixed
         * clock table.  Without pScrn->progClock, X checks modes against
         * pScrn->clock[] (empty here).
         */
        pScrn->progClock = TRUE;
        clockRanges->ClockMulFactor = 1;
        clockRanges->ClockDivFactor = 1;

        /*
         * Every mode was rejected with "insufficient memory for mode",
         * including 640x350, so X sees no usable video memory.  The X
         * framebuffer is system memory for now (no NVKMS surface yet);
         * advertise 256 MB (videoRam is in KB) so mode validation passes.
         */
        if (pScrn->videoRam <= 0)
            pScrn->videoRam = 256 * 1024;
        xf86DrvMsg(pScrn->scrnIndex, X_INFO,
                   "PreInit diag: videoRam=%d KB progClock=%d\n",
                   pScrn->videoRam, (int)pScrn->progClock);

        /*
         * Diagnostic: how many modes in the monitor list pass the monitor
         * hsync/vrefresh check, and what do the first few look like?
         */
        {
            DisplayModePtr p = pScrn->monitor->Modes;
            int total = 0, monOk = 0, shown = 0;

            while (p) {
                total++;
                if (xf86CheckModeForMonitor(p, pScrn->monitor) == MODE_OK) {
                    monOk++;
                    if (shown < 8) {
                        shown++;
                        xf86DrvMsg(pScrn->scrnIndex, X_INFO,
                                   "PreInit diag: monitor-ok mode %s clk=%d "
                                   "%dx%d flags=0x%x type=0x%x\n",
                                   p->name ? p->name : "(null)", p->Clock,
                                   p->HDisplay, p->VDisplay,
                                   (unsigned)p->Flags, (unsigned)p->type);
                    }
                }
                p = p->next;
                if (p == pScrn->monitor->Modes)
                    break;
            }
            xf86DrvMsg(pScrn->scrnIndex, X_INFO,
                       "PreInit diag: monitor list %d modes, %d pass monitor "
                       "check, display->virtual %dx%d\n", total, monOk,
                       pScrn->display->virtualX, pScrn->display->virtualY);
        }

        /*
         * Every mode that passes the clock and monitor checks is rejected
         * with "width requires unsupported line pitch" (31) or "insufficient
         * memory" (2).  The pitch arguments are suspect, so try several
         * argument sets and stop at the first that yields modes.  Each try
         * is logged with the per-mode status codes.
         */
        {
            static int pitchList[] = { 640, 800, 1024, 1280, 1360, 1366, 1440,
                                       1600, 1680, 1920, 2048, 2560, 3840, 0 };
            struct {
                int *linePitches; int minPitch; int maxPitch; int pitchInc;
                int minHeight; int maxHeight; int aperture;
            } tries[5];
            int bpp = pScrn->bitsPerPixel;
            int t, ntries = 5;

            /* 0: original arguments */
            tries[0].linePitches = NULL; tries[0].minPitch = 256;
            tries[0].maxPitch = 8192; tries[0].pitchInc = bpp * 32;
            tries[0].minHeight = 128; tries[0].maxHeight = 8192;
            tries[0].aperture = 0x7fffffff;
            /* 1: same layout as the X "dummy" driver */
            tries[1].linePitches = NULL; tries[1].minPitch = 256;
            tries[1].maxPitch = 8192; tries[1].pitchInc = 8 * bpp;
            tries[1].minHeight = 128; tries[1].maxHeight = 2048;
            tries[1].aperture = pScrn->videoRam * 1024;
            /* 2: no pitch granularity beyond one byte, no minimum */
            tries[2].linePitches = NULL; tries[2].minPitch = 0;
            tries[2].maxPitch = 16384; tries[2].pitchInc = 8;
            tries[2].minHeight = 0; tries[2].maxHeight = 16384;
            tries[2].aperture = 0x7fffffff;
            /* 3: pitchInc given as 32 */
            tries[3].linePitches = NULL; tries[3].minPitch = 256;
            tries[3].maxPitch = 8192; tries[3].pitchInc = 32;
            tries[3].minHeight = 128; tries[3].maxHeight = 8192;
            tries[3].aperture = 0x7fffffff;
            /* 4: explicit list of line pitches */
            tries[4].linePitches = pitchList; tries[4].minPitch = 256;
            tries[4].maxPitch = 8192; tries[4].pitchInc = 8 * bpp;
            tries[4].minHeight = 128; tries[4].maxHeight = 8192;
            tries[4].aperture = 0x7fffffff;

            nModes = 0;
            for (t = 0; t < ntries && nModes <= 0; t++) {
                DisplayModePtr q = pScrn->monitor->Modes;
                int shown = 0;

                nModes = xf86ValidateModes(pScrn, pScrn->monitor->Modes,
                                           pScrn->display->modes, clockRanges,
                                           tries[t].linePitches,
                                           tries[t].minPitch,
                                           tries[t].maxPitch,
                                           tries[t].pitchInc,
                                           tries[t].minHeight,
                                           tries[t].maxHeight,
                                           pScrn->display->virtualX,
                                           pScrn->display->virtualY,
                                           tries[t].aperture,
                                           LOOKUP_BEST_REFRESH);
                xf86DrvMsg(pScrn->scrnIndex, X_INFO,
                           "PreInit diag: try %d xf86ValidateModes returned %d "
                           "(pitch %d..%d inc %d height %d..%d aperture %d)\n",
                           t, nModes, tries[t].minPitch, tries[t].maxPitch,
                           tries[t].pitchInc, tries[t].minHeight,
                           tries[t].maxHeight, tries[t].aperture);
                /* status code of the first few modes that pass the monitor */
                while (q && shown < 6) {
                    if (xf86CheckModeForMonitor(q, pScrn->monitor) == MODE_OK) {
                        shown++;
                        xf86DrvMsg(pScrn->scrnIndex, X_INFO,
                                   "PreInit diag: try %d mode %s %dx%d "
                                   "status=%d\n", t,
                                   q->name ? q->name : "(null)",
                                   q->HDisplay, q->VDisplay, (int)q->status);
                    }
                    q = q->next;
                    if (q == pScrn->monitor->Modes)
                        break;
                }
            }
        }
        free(clockRanges);

        if (nModes <= 0) {
            xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "No valid modes\n");
            return FALSE;
        }

        xf86PruneDriverModes(pScrn);
        pScrn->currentMode = pScrn->modes;
        xf86PrintModes(pScrn);
        xf86SetDpi(pScrn, 0, 0);
    }

    /*
     * Create one RandR 1.2 CRTC and one output for the selected NVKMS dpy.
     * From this point mode changes and per-output DPMS are routed through the
     * xf86Crtc/xf86Output callbacks in nvidia_mode.c.
     */
    if (!NVIDIARandRPreInit(pScrn)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "RandR CRTC/output initialization failed\n");
        return FALSE;
    }

    if (!xf86LoadSubModule(pScrn, "fb")) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "Cannot load fb module\n");
        return FALSE;
    }
    if (!xf86LoadSubModule(pScrn, "shadow")) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "Cannot load shadow module\n");
        return FALSE;
    }

    xf86DrvMsg(pScrn->scrnIndex, X_INFO, "PreInit complete: %dx%d\n",
               pScrn->virtualX, pScrn->virtualY);
    return TRUE;
}

/*
 * FreeScreen - cleanup
 */
void
NVIDIAFreeScreen(ScrnInfoPtr pScrn)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);

    if (pNv) {
        NVIDIACloseNVKMS(pNv);
        free(pNv);
        pScrn->driverPrivate = NULL;
    }
}

/*
 * ValidMode - check if mode is valid
 */
ModeStatus
NVIDIAValidMode(ScrnInfoPtr pScrn, DisplayModePtr mode, Bool verbose, int flags)
{
    /* For now, accept any mode */
    return MODE_OK;
}

/*
 * SwitchMode - change video mode
 */
Bool
NVIDIASwitchMode(ScrnInfoPtr pScrn, DisplayModePtr mode)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);

    if (pNv->crtc == NULL)
        return FALSE;

    return xf86SetSingleMode(pScrn, mode, RR_Rotate_0);
}

/*
 * AdjustFrame - pan viewport
 */
void
NVIDIAAdjustFrame(ScrnInfoPtr pScrn, int x, int y)
{
    /* Not implemented yet */
}

/*
 * EnterVT - acquire VT
 */
Bool
NVIDIAEnterVT(ScrnInfoPtr pScrn)
{
    NVIDIAPtr pNv = NVIDIAP(pScrn);

    if (!pNv->owns_display && !NVIDIAGrabOwnership(pNv)) {
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "Failed to reacquire NVKMS ownership on VT entry\n");
        return FALSE;
    }

    pScrn->vtSema = TRUE;
    if (!xf86SetDesiredModes(pScrn)) {
        pScrn->vtSema = FALSE;
        NVIDIAReleaseOwnership(pNv);
        return FALSE;
    }

    return TRUE;
}

/*
 * LeaveVT - release VT
 */
void
NVIDIALeaveVT(ScrnInfoPtr pScrn)
{
    pScrn->vtSema = FALSE;
    NVIDIAModeRestore(pScrn);
}
