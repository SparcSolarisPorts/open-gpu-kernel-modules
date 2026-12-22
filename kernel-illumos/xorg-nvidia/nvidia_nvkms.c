/*
 * nvidia_nvkms.c - NVKMS interface wrappers
 */

#include "nvidia.h"
#include "nvUnixVersion.h"
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <sys/ioctl.h>

/* Same as in nvkmsprobe */
#define NVKP_IOWR \
    (0xc0000000U | ((unsigned int)sizeof(struct NvKmsIoctlParams) << 16) | \
     ((unsigned int)NVKMS_IOCTL_MAGIC << 8) | (unsigned int)NVKMS_IOCTL_CMD)

static int
nvkms_call(int fd, NvU32 cmd, void *params, size_t size)
{
    struct NvKmsIoctlParams p;

    memset(&p, 0, sizeof(p));
    p.cmd = cmd;
    p.size = (NvU32)size;
    p.address = (NvU64)(NvUPtr)params;

    return ioctl(fd, (int)NVKP_IOWR, &p);
}

/*
 * Open NVKMS device
 */
Bool
NVIDIAOpenNVKMS(NVIDIAPtr pNv)
{
    /* Open nvidia-modeset */
    pNv->fd = open("/dev/nvidia-modeset", O_RDWR);
    if (pNv->fd < 0) {
        xf86Msg(X_ERROR, "NVIDIA: open(/dev/nvidia-modeset) failed: %s (errno %d)\n",
                strerror(errno), errno);
        return FALSE;
    }

    /* Open nvidia0 to keep GPU active */
    pNv->gpu_fd = open("/dev/nvidia0", O_RDWR);
    if (pNv->gpu_fd < 0) {
        xf86Msg(X_ERROR, "NVIDIA: open(/dev/nvidia0) failed: %s (errno %d)\n",
                strerror(errno), errno);
        close(pNv->fd);
        pNv->fd = -1;
        return FALSE;
    }

    return TRUE;
}

/*
 * Close NVKMS device
 */
void
NVIDIACloseNVKMS(NVIDIAPtr pNv)
{
    if (pNv->fd >= 0) {
        close(pNv->fd);
        pNv->fd = -1;
    }

    if (pNv->gpu_fd >= 0) {
        close(pNv->gpu_fd);
        pNv->gpu_fd = -1;
    }
}

/*
 * Allocate NVKMS device
 */
Bool
NVIDIAAllocDevice(NVIDIAPtr pNv)
{
    struct NvKmsAllocDeviceParams alloc;

    memset(&alloc, 0, sizeof(alloc));
    strncpy(alloc.request.versionString, NV_VERSION_STRING,
            sizeof(alloc.request.versionString) - 1);
    alloc.request.deviceId.rmDeviceId = 0;
    alloc.request.no3d = NV_TRUE;
    alloc.request.enableConsoleHotplugHandling = NV_TRUE;

    if (nvkms_call(pNv->fd, NVKMS_IOCTL_ALLOC_DEVICE, &alloc,
                   sizeof(alloc)) != 0) {
        return FALSE;
    }

    if (alloc.reply.status != NVKMS_ALLOC_DEVICE_STATUS_SUCCESS) {
        return FALSE;
    }

    pNv->device_handle = alloc.reply.deviceHandle;
    pNv->num_heads = alloc.reply.numHeads;

    if (alloc.reply.numDisps > 0) {
        pNv->disp_handle = alloc.reply.dispHandles[0];
    }

    return TRUE;
}

/*
 * Query display info
 */
Bool
NVIDIAQueryDisp(NVIDIAPtr pNv)
{
    struct NvKmsQueryDispParams disp;

    memset(&disp, 0, sizeof(disp));
    disp.request.deviceHandle = pNv->device_handle;
    disp.request.dispHandle = pNv->disp_handle;

    if (nvkms_call(pNv->fd, NVKMS_IOCTL_QUERY_DISP, &disp,
                   sizeof(disp)) != 0) {
        return FALSE;
    }

    pNv->num_connectors = disp.reply.numConnectors;
    pNv->boot_dpys = nvDpyIdListToNvU32(disp.reply.bootDpys);
    pNv->selected_dpy = pNv->boot_dpys;
    memcpy(pNv->connectors, disp.reply.connectorHandles,
           sizeof(pNv->connectors));

    return TRUE;
}

/*
 * Log every connector and its display, and choose the display to drive.
 *
 * wanted is the xorg.conf "DisplayId" value, or 0 for none.  A wanted id
 * must be the dpy id of one of this disp's connectors (the "dpy 0x...")
 * values printed below); anything else is reported and the boot display is
 * used instead.  Nothing here changes what is on screen.
 */
void
NVIDIAEnumerateDpys(NVIDIAPtr pNv, int scrnIndex, NvU32 wanted)
{
    static struct NvKmsQueryDpyDynamicDataParams dyn;  /* has an EDID buffer */
    struct NvKmsQueryConnectorStaticDataParams st;
    NvBool found = NV_FALSE;
    NvU32 dpDpy = 0;            /* first connected DisplayPort dpy, if any */
    int i, n = pNv->num_connectors;

    if (n > NVKMS_MAX_CONNECTORS_PER_DISP)
        n = NVKMS_MAX_CONNECTORS_PER_DISP;

    for (i = 0; i < n; i++) {
        NvU32 dpy;
        NvBool nvkms_dpy_connected = NV_FALSE;

        memset(&st, 0, sizeof(st));
        st.request.deviceHandle = pNv->device_handle;
        st.request.dispHandle = pNv->disp_handle;
        st.request.connectorHandle = pNv->connectors[i];
        if (nvkms_call(pNv->fd, NVKMS_IOCTL_QUERY_CONNECTOR_STATIC_DATA, &st,
                       sizeof(st)) != 0) {
            xf86DrvMsg(scrnIndex, X_WARNING,
                       "Connector %d: static data query failed (errno %d)\n",
                       i, errno);
            continue;
        }
        dpy = nvDpyIdToNvU32(st.reply.dpyId);

        memset(&dyn, 0, sizeof(dyn));
        dyn.request.deviceHandle = pNv->device_handle;
        dyn.request.dispHandle = pNv->disp_handle;
        dyn.request.dpyId = st.reply.dpyId;
        if (nvkms_call(pNv->fd, NVKMS_IOCTL_QUERY_DPY_DYNAMIC_DATA, &dyn,
                       sizeof(dyn)) != 0) {
            xf86DrvMsg(scrnIndex, X_INFO,
                       "Connector %d: %s-%u dpy 0x%08x (dynamic query "
                       "failed, errno %d)%s\n",
                       i, NvKmsConnectorTypeString(st.reply.type),
                       (unsigned)st.reply.typeIndex, (unsigned)dpy, errno,
                       (dpy & pNv->boot_dpys) ? " [boot]" : "");
        } else {
            nvkms_dpy_connected = dyn.reply.connected;
            dyn.reply.name[sizeof(dyn.reply.name) - 1] = '\0';
            xf86DrvMsg(scrnIndex, X_INFO,
                       "Connector %d: %s-%u dpy 0x%08x %s \"%s\" max %ux%u%s\n",
                       i, NvKmsConnectorTypeString(st.reply.type),
                       (unsigned)st.reply.typeIndex, (unsigned)dpy,
                       dyn.reply.connected ? "connected" : "not connected",
                       dyn.reply.name,
                       (unsigned)dyn.reply.maxWidthInPixels,
                       (unsigned)dyn.reply.maxHeightInPixels,
                       (dpy & pNv->boot_dpys) ? " [boot]" : "");
        }

        if (wanted != 0 && dpy == wanted)
            found = NV_TRUE;
        if (dpDpy == 0 && st.reply.type == NVKMS_CONNECTOR_TYPE_DP &&
            nvkms_dpy_connected)
            dpDpy = dpy;
    }

    if (wanted == 0 && dpDpy != 0) {
        /* No explicit choice: prefer a connected DisplayPort display. */
        pNv->selected_dpy = dpDpy;
        xf86DrvMsg(scrnIndex, X_INFO,
                   "Driving the connected DisplayPort display 0x%08x "
                   "(boot display is 0x%08x; set Option \"DisplayId\" to "
                   "override)\n",
                   (unsigned)dpDpy, (unsigned)pNv->boot_dpys);
    } else if (wanted == 0) {
        pNv->selected_dpy = pNv->boot_dpys;
        xf86DrvMsg(scrnIndex, X_INFO,
                   "No connected DisplayPort display; driving the boot "
                   "display 0x%08x (set Option \"DisplayId\" to a dpy id "
                   "above to use another)\n",
                   (unsigned)pNv->selected_dpy);
    } else if (found) {
        pNv->selected_dpy = wanted;
        xf86DrvMsg(scrnIndex, X_CONFIG,
                   "Driving display 0x%08x (Option \"DisplayId\")\n",
                   (unsigned)wanted);
    } else {
        pNv->selected_dpy = pNv->boot_dpys;
        xf86DrvMsg(scrnIndex, X_WARNING,
                   "Option \"DisplayId\" 0x%08x matches no connector; "
                   "driving the boot display 0x%08x\n",
                   (unsigned)wanted, (unsigned)pNv->selected_dpy);
    }
}

/*
 * Grab display ownership
 */
Bool
NVIDIAGrabOwnership(NVIDIAPtr pNv)
{
    struct NvKmsGrabOwnershipParams grab;

    memset(&grab, 0, sizeof(grab));
    grab.request.deviceHandle = pNv->device_handle;

    if (nvkms_call(pNv->fd, NVKMS_IOCTL_GRAB_OWNERSHIP, &grab,
                   sizeof(grab)) != 0) {
        return FALSE;
    }

    return TRUE;
}

/*
 * Release display ownership
 */
void
NVIDIAReleaseOwnership(NVIDIAPtr pNv)
{
    struct NvKmsReleaseOwnershipParams release;

    memset(&release, 0, sizeof(release));
    release.request.deviceHandle = pNv->device_handle;

    nvkms_call(pNv->fd, NVKMS_IOCTL_RELEASE_OWNERSHIP, &release,
               sizeof(release));
}

/*
 * Power the selected display on or off (DPMS). NVKMS puts a DisplayPort sink
 * into its low-power state (nvDPDeviceSetPowerState) or sends the monitor
 * power request for other connectors; the head keeps scanning out. Without
 * this X only paints the screen black and the monitor stays awake.
 */
Bool
NVIDIASetDpms(NVIDIAPtr pNv, Bool on)
{
    struct NvKmsSetDpyAttributeParams p;

    if (pNv->selected_dpy == 0)
        return FALSE;

    memset(&p, 0, sizeof(p));
    p.request.deviceHandle = pNv->device_handle;
    p.request.dispHandle = pNv->disp_handle;
    p.request.dpyId = nvNvU32ToDpyId(pNv->selected_dpy);
    p.request.attribute = NV_KMS_DPY_ATTRIBUTE_DPMS;
    p.request.value = on ? NV_KMS_DPY_ATTRIBUTE_DPMS_ON :
                           NV_KMS_DPY_ATTRIBUTE_DPMS_OFF;

    if (nvkms_call(pNv->fd, NVKMS_IOCTL_SET_DPY_ATTRIBUTE, &p, sizeof(p)) != 0) {
        xf86Msg(X_ERROR, "NVIDIA: DPMS %s on dpy 0x%08x failed: errno %d (%s)\n",
                on ? "on" : "off", pNv->selected_dpy, errno, strerror(errno));
        return FALSE;
    }

    xf86Msg(X_INFO, "NVIDIA: DPMS %s on dpy 0x%08x\n", on ? "on" : "off",
            pNv->selected_dpy);
    return TRUE;
}

/*
 * Register the vidmem buffer (exported to rmfb.export_fd) as a surface.
 */
Bool
NVIDIARegisterSurface(NVIDIAPtr pNv)
{
    struct NvKmsRegisterSurfaceParams reg;

    memset(&reg, 0, sizeof(reg));
    reg.request.deviceHandle = pNv->device_handle;
    reg.request.useFd = NV_TRUE;
    reg.request.planes[0].u.fd = pNv->rmfb.export_fd;
    reg.request.planes[0].pitch = pNv->fb_pitch;
    reg.request.planes[0].rmObjectSizeInBytes = pNv->fb_size;
    reg.request.widthInPixels = pNv->fb_width;
    reg.request.heightInPixels = pNv->fb_height;
    reg.request.layout = NvKmsSurfaceMemoryLayoutPitch;
    reg.request.format = NvKmsSurfaceMemoryFormatA8R8G8B8;
    reg.request.noDisplayCaching = NV_TRUE;
    reg.request.isoType = NVKMS_MEMORY_ISO;

    if (nvkms_call(pNv->fd, NVKMS_IOCTL_REGISTER_SURFACE, &reg,
                   sizeof(reg)) != 0) {
        return FALSE;
    }
    if (reg.reply.surfaceHandle == 0) {
        return FALSE;
    }

    pNv->surface_handle = reg.reply.surfaceHandle;
    return TRUE;
}

void
NVIDIAUnregisterSurface(NVIDIAPtr pNv)
{
    struct NvKmsUnregisterSurfaceParams unreg;

    if (pNv->surface_handle == 0) {
        return;
    }

    memset(&unreg, 0, sizeof(unreg));
    unreg.request.deviceHandle = pNv->device_handle;
    unreg.request.surfaceHandle = pNv->surface_handle;
    nvkms_call(pNv->fd, NVKMS_IOCTL_UNREGISTER_SURFACE, &unreg,
               sizeof(unreg));
    pNv->surface_handle = 0;
}

/*
 * SET_MODE only reports "invalid mode". Run the same mode through
 * NVKMS_IOCTL_VALIDATE_MODE with verbose validation and log NVKMS's own
 * explanation of which check rejected it.
 */
static void
NVIDIAValidateModeDiag(NVIDIAPtr pNv, const struct NvKmsMode *mode,
                       NvU32 dpyId, NvU32 overrides)
{
    static struct NvKmsValidateModeParams vm;
    static char info[NVKMS_MODE_VALIDATION_MAX_INFO_STRING_LENGTH];

    memset(&vm, 0, sizeof(vm));
    memset(info, 0, sizeof(info));
    vm.request.deviceHandle = pNv->device_handle;
    vm.request.dispHandle = pNv->disp_handle;
    vm.request.dpyId = nvNvU32ToDpyId(dpyId);
    vm.request.modeValidation.verboseModeValidation = NV_TRUE;
    vm.request.modeValidation.moreVerboseModeValidation = NV_TRUE;
    vm.request.modeValidation.overrides = overrides;
    vm.request.mode = *mode;
    vm.request.infoStringSize = sizeof(info);
    vm.request.pInfoString = nvKmsPointerToNvU64(info);

    if (nvkms_call(pNv->fd, NVKMS_IOCTL_VALIDATE_MODE, &vm, sizeof(vm)) != 0) {
        int e = errno;

        xf86Msg(X_ERROR, "NVIDIA: VALIDATE_MODE ioctl failed: errno %d (%s)\n",
                e, strerror(e));
    }
    info[sizeof(info) - 1] = '\0';
    xf86Msg(X_ERROR, "NVIDIA: VALIDATE_MODE valid=%d, %u bytes of explanation:\n%s\n",
            (int)vm.reply.valid, (unsigned int)vm.reply.infoStringLenWritten,
            info);
}

/*
 * Set the mode on head 0 of disp 0 for one display, scanning out the
 * registered surface. Returns 0 on success, the NVKMS set-mode status
 * otherwise, or -1 if the ioctl itself failed.
 */
int
NVIDIASetModeRequest(NVIDIAPtr pNv, DisplayModePtr mode, NvU32 dpyId,
                     int *headStatus)
{
    static struct NvKmsSetModeParams sm;   /* large; keep off the stack */
    struct NvKmsMode *m;
    NvU64 clk = (NvU64)mode->Clock * 1000ULL;

    memset(&sm, 0, sizeof(sm));
    sm.request.deviceHandle = pNv->device_handle;
    sm.request.commit = NV_TRUE;
    sm.request.requestedDispsBitMask = 1U;
    sm.request.disp[0].requestedHeadsBitMask = 1U;
    sm.request.disp[0].head[0].dpyIdList =
        nvAddDpyIdToEmptyDpyIdList(nvNvU32ToDpyId(dpyId));

    m = &sm.request.disp[0].head[0].mode;
    m->timings.pixelClockHz = clk;
    m->timings.hVisible = mode->HDisplay;
    m->timings.hSyncStart = mode->HSyncStart;
    m->timings.hSyncEnd = mode->HSyncEnd;
    m->timings.hTotal = mode->HTotal;
    m->timings.vVisible = mode->VDisplay;
    m->timings.vSyncStart = mode->VSyncStart;
    m->timings.vSyncEnd = mode->VSyncEnd;
    m->timings.vTotal = mode->VTotal;
    m->timings.RRx1k = (NvU32)((clk * 1000ULL) /
                               ((NvU64)mode->HTotal * mode->VTotal));
    /* Polarity is positive unless [hv]SyncNeg is set; [hv]SyncPos is ignored. */
    m->timings.hSyncNeg = (mode->Flags & V_NHSYNC) ? NV_TRUE : NV_FALSE;
    m->timings.vSyncNeg = (mode->Flags & V_NVSYNC) ? NV_TRUE : NV_FALSE;
    m->timings.hSyncPos = !m->timings.hSyncNeg;
    m->timings.vSyncPos = !m->timings.vSyncNeg;
    m->timings.interlaced = (mode->Flags & V_INTERLACE) ? NV_TRUE : NV_FALSE;
    m->timings.doubleScan = (mode->Flags & V_DBLSCAN) ? NV_TRUE : NV_FALSE;
    strncpy(m->name, mode->name ? mode->name : "mode", sizeof(m->name) - 1);

    /*
     * The size the head fetches from the surface. NVKMS rejects the mode
     * (head status INVALID_MODE) when this is left at 0x0, because SET_MODE
     * always passes it to nvConstructHwModeTimingsEvo(), which fails on a
     * non-positive size (nvkms-evo.c). Scan out the whole visible area.
     */
    sm.request.disp[0].head[0].viewPortSizeIn.width = mode->HDisplay;
    sm.request.disp[0].head[0].viewPortSizeIn.height = mode->VDisplay;

    sm.request.disp[0].head[0].modeValidationParams.overrides =
        NVKMS_MODE_VALIDATION_ALLOW_NON_EDID_MODES |
        NVKMS_MODE_VALIDATION_NO_TOTAL_SIZE_CHECK;

    sm.request.disp[0].head[0].flip.layer[0].surface.specified = NV_TRUE;
    sm.request.disp[0].head[0].flip.layer[0].surface.handle[0] =
        pNv->surface_handle;
    sm.request.disp[0].head[0].flip.layer[0].minPresentInterval = 1;

    /*
     * Source and destination size of the main layer. In-tree clients (kapi,
     * nvkms-console-restore.c) always set both; left unset they stay 0x0 and
     * the window format and scaling checks in nvValidateFlipEvoHwState()
     * reject the flip (head status INVALID_FLIP). 1:1, no scaling, at 0,0.
     */
    sm.request.disp[0].head[0].flip.layer[0].sizeIn.specified = NV_TRUE;
    sm.request.disp[0].head[0].flip.layer[0].sizeIn.val.width = mode->HDisplay;
    sm.request.disp[0].head[0].flip.layer[0].sizeIn.val.height = mode->VDisplay;
    sm.request.disp[0].head[0].flip.layer[0].sizeOut.specified = NV_TRUE;
    sm.request.disp[0].head[0].flip.layer[0].sizeOut.val.width = mode->HDisplay;
    sm.request.disp[0].head[0].flip.layer[0].sizeOut.val.height = mode->VDisplay;
    sm.request.disp[0].head[0].flip.layer[0].outputPosition.specified = NV_TRUE;
    sm.request.disp[0].head[0].flip.layer[0].outputPosition.val.x = 0;
    sm.request.disp[0].head[0].flip.layer[0].outputPosition.val.y = 0;

    if (nvkms_call(pNv->fd, NVKMS_IOCTL_SET_MODE, &sm, sizeof(sm)) != 0) {
        int e = errno;

        /*
         * NVKMS makes the ioctl fail (EPERM) when the mode set is refused,
         * but it still copies the reply out, and the reply says why.
         */
        xf86Msg(X_ERROR,
                "NVIDIA: SET_MODE ioctl failed: errno %d (%s); reply status %d, "
                "head status %d; mode %dx%d clock %d kHz flags 0x%x "
                "(timings H %d %d %d %d, V %d %d %d %d)\n",
                e, strerror(e), (int)sm.reply.status,
                (int)sm.reply.disp[0].head[0].status,
                mode->HDisplay, mode->VDisplay, mode->Clock,
                (unsigned int)mode->Flags,
                mode->HDisplay, mode->HSyncStart, mode->HSyncEnd,
                mode->HTotal, mode->VDisplay, mode->VSyncStart,
                mode->VSyncEnd, mode->VTotal);
        if (headStatus != NULL) {
            *headStatus = (int)sm.reply.disp[0].head[0].status;
        }
        NVIDIAValidateModeDiag(pNv, m, dpyId,
            sm.request.disp[0].head[0].modeValidationParams.overrides);
        return -1;
    }

    if (headStatus != NULL) {
        *headStatus = (int)sm.reply.disp[0].head[0].status;
    }
    return (int)sm.reply.status;
}
