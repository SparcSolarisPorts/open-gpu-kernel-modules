/*
 * nvidia_driver.c - Main X driver entry points
 */

#include "nvidia.h"
#include "xf86Module.h"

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

/* PCI IDs we support */
static const struct pci_id_match nvidia_device_match[] = {
    { PCI_VENDOR_NVIDIA, PCI_MATCH_ANY, PCI_MATCH_ANY, PCI_MATCH_ANY, 0, 0, 0 },
    { 0, 0, 0, 0, 0, 0, 0 }
};

/* Driver options */
typedef enum {
    OPTION_NOACCEL,
    OPTION_SHADOW_FB
} NVIDIAOpts;

static const OptionInfoRec NVIDIAOptions[] = {
    { OPTION_NOACCEL,   "NoAccel",   OPTV_BOOLEAN, {0}, FALSE },
    { OPTION_SHADOW_FB, "ShadowFB",  OPTV_BOOLEAN, {0}, FALSE },
    { -1,               NULL,        OPTV_NONE,    {0}, FALSE }
};

/* Forward declarations */
static Bool NVIDIAProbe(DriverPtr drv, int flags);
static const OptionInfoRec *NVIDIAAvailableOptions(int chipid, int busid);
static void NVIDIAIdentify(int flags);

/* Driver record */
_X_EXPORT DriverRec NVIDIA = {
    NVIDIA_VERSION,
    NVIDIA_DRIVER_NAME,
    NVIDIAIdentify,
    NVIDIAProbe,
    NVIDIAAvailableOptions,
    NULL,
    0,
    NULL,
    nvidia_device_match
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
 * Probe - detect NVIDIA GPU
 */
static Bool
NVIDIAProbe(DriverPtr drv, int flags)
{
    int i, numDevSections, numUsed;
    GDevPtr *devSections;
    Bool foundScreen = FALSE;
    int *usedChips = NULL;

    /* For old probe method, we must create screens here */
    if ((numDevSections = xf86MatchDevice(NVIDIA_DRIVER_NAME, &devSections)) <= 0) {
        return FALSE;
    }

    /* Match PCI devices */
    numUsed = xf86MatchPciInstances(NVIDIA_NAME, PCI_VENDOR_NVIDIA,
                                    NULL, NULL, devSections, numDevSections,
                                    drv, &usedChips);

    if (numUsed <= 0) {
        free(devSections);
        return FALSE;
    }

    for (i = 0; i < numUsed; i++) {
        ScrnInfoPtr pScrn;

        /* Allocate a screen for this entity */
        if ((pScrn = xf86ConfigPciEntity(NULL, 0, usedChips[i],
                                         NULL, NULL, NULL, NULL, NULL, NULL)) == NULL) {
            continue;
        }

        /* Set up function pointers */
        pScrn->driverVersion = NVIDIA_VERSION;
        pScrn->driverName = NVIDIA_DRIVER_NAME;
        pScrn->name = NVIDIA_NAME;
        pScrn->Probe = NVIDIAProbe;
        pScrn->PreInit = NVIDIAPreInit;
        pScrn->ScreenInit = NVIDIAScreenInit;
        pScrn->SwitchMode = NVIDIASwitchMode;
        pScrn->AdjustFrame = NVIDIAAdjustFrame;
        pScrn->EnterVT = NVIDIAEnterVT;
        pScrn->LeaveVT = NVIDIALeaveVT;
        pScrn->FreeScreen = NVIDIAFreeScreen;
        pScrn->ValidMode = NVIDIAValidMode;

        foundScreen = TRUE;
    }

    free(devSections);
    free(usedChips);

    if (foundScreen) {
        xf86Msg(X_INFO, "NVIDIA: GPU probe successful\n");
    }

    return foundScreen;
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

    /* Set default mode - 1920x1080 for now */
    pScrn->display->virtualX = 1920;
    pScrn->display->virtualY = 1080;

    /* Set depth and bpp */
    if (!xf86SetDepthBpp(pScrn, 24, 24, 32, Support32bppFb)) {
        return FALSE;
    }

    /* Set default visual */
    if (!xf86SetDefaultVisual(pScrn, -1)) {
        return FALSE;
    }

    /* Set gamma */
    {
        Gamma gamma;
        gamma.red = gamma.green = gamma.blue = 1.0;
        if (!xf86SetGamma(pScrn, gamma)) {
            return FALSE;
        }
    }

    xf86DrvMsg(pScrn->scrnIndex, X_INFO, "PreInit complete\n");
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
    return NVIDIAModeInit(pScrn, mode);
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
    return NVIDIAModeInit(pScrn, pScrn->currentMode);
}

/*
 * LeaveVT - release VT
 */
void
NVIDIALeaveVT(ScrnInfoPtr pScrn)
{
    NVIDIAModeRestore(pScrn);
}
