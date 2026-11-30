/*
 * nvdpyprobe: read-only NVKMS client that lists every connector and display
 * on GPU 0: connector type, connected state, display name, which heads can
 * drive it, maximum pixel clock, and the parsed EDID text.
 *
 * It does not take modeset ownership and does not change what the displays
 * show. Use it to find out which output is the HDMI TV and which is the
 * DP-to-VGA monitor, and which modes each one's EDID lists.
 *
 * Build (from the top of the repository, on the target):
 *
 *   gcc -m64 -Wall -o /tmp/nvdpyprobe kernel-illumos/nvdpyprobe.c \
 *     -Isrc/nvidia-modeset/interface -Isrc/common/unix/common/inc \
 *     -Isrc/common/sdk/nvidia/inc -Isrc/common/sdk/nvidia/inc/hw \
 *     -Isrc/common/inc -Ikernel-open/nvidia-modeset
 *
 * Run:
 *
 *   sudo /tmp/nvdpyprobe       connector and display summary
 *   sudo /tmp/nvdpyprobe -v    also print the EDID text for each display
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#if defined(__sun)
#include <stropts.h>
#else
#include <sys/ioctl.h>
#endif

#include <nvtypes.h>
#include "nvkms-api.h"
#include "nvkms-ioctl.h"
#include "nvUnixVersion.h"

/* Same layout as _IOWR('m', 0, struct NvKmsIoctlParams) on Solaris and Linux. */
#define NVKP_IOWR \
    (0xc0000000U | ((unsigned int)sizeof (struct NvKmsIoctlParams) << 16) | \
     ((unsigned int)NVKMS_IOCTL_MAGIC << 8) | (unsigned int)NVKMS_IOCTL_CMD)

static int nfail;

static int
nvkms_call(int fd, NvU32 cmd, void *params, size_t size, const char *what)
{
    struct NvKmsIoctlParams p;

    memset(&p, 0, sizeof (p));
    p.cmd = cmd;
    p.size = (NvU32)size;
    p.address = (NvU64)(NvUPtr)params;

    if (ioctl(fd, (int)NVKP_IOWR, &p) != 0) {
        printf("%-22s ioctl failed: errno %d (%s)\n", what, errno,
            strerror(errno));
        nfail++;
        return (-1);
    }
    return (0);
}

/* These replies are large (the EDID text alone is 32 KB), so keep them static. */
static struct NvKmsAllocDeviceParams alloc;
static struct NvKmsQueryDispParams disp;
static struct NvKmsQueryConnectorStaticDataParams conn;
static struct NvKmsQueryConnectorDynamicDataParams conndyn;
static struct NvKmsQueryDpyStaticDataParams dpystat;
static struct NvKmsQueryDpyDynamicDataParams dpydyn;

static void
show_dpy(int fd, NvKmsDeviceHandle dev, NvKmsDispHandle dh, NVDpyId dpyId,
    int verbose)
{
    unsigned int dpyNum = (unsigned int)nvDpyIdToNvU32(dpyId);

    memset(&dpystat, 0, sizeof (dpystat));
    dpystat.request.deviceHandle = dev;
    dpystat.request.dispHandle = dh;
    dpystat.request.dpyId = dpyId;
    if (nvkms_call(fd, NVKMS_IOCTL_QUERY_DPY_STATIC_DATA, &dpystat,
        sizeof (dpystat), "query dpy static") == 0) {
        printf("    dpy 0x%08x: headMask 0x%x connector 0x%08x type %u "
            "mobileInternal %d isDpMST %d\n", dpyNum,
            (unsigned int)dpystat.reply.headMask,
            (unsigned int)dpystat.reply.connectorHandle,
            (unsigned int)dpystat.reply.type,
            (int)dpystat.reply.mobileInternal, (int)dpystat.reply.isDpMST);
    }

    memset(&dpydyn, 0, sizeof (dpydyn));
    dpydyn.request.deviceHandle = dev;
    dpydyn.request.dispHandle = dh;
    dpydyn.request.dpyId = dpyId;
    if (nvkms_call(fd, NVKMS_IOCTL_QUERY_DPY_DYNAMIC_DATA, &dpydyn,
        sizeof (dpydyn), "query dpy dynamic") != 0) {
        return;
    }
    printf("      connected %d name \"%.*s\"\n", (int)dpydyn.reply.connected,
        (int)sizeof (dpydyn.reply.name), dpydyn.reply.name);
    printf("      maxPixelClockKHz %u maxWidth %u maxHeight %u "
        "size %ux%u cm\n", (unsigned int)dpydyn.reply.maxPixelClockKHz,
        (unsigned int)dpydyn.reply.maxWidthInPixels,
        (unsigned int)dpydyn.reply.maxHeightInPixels,
        (unsigned int)dpydyn.reply.physicalDimensions.widthInCM,
        (unsigned int)dpydyn.reply.physicalDimensions.heightInCM);
    printf("      edid valid %d size %u\n", (int)dpydyn.reply.edid.valid,
        (unsigned int)dpydyn.reply.edid.bufferSize);
    if (verbose && dpydyn.reply.edid.bufferSize != 0) {
        printf("      ---- EDID text ----\n%.*s\n      ---- end EDID ----\n",
            (int)sizeof (dpydyn.reply.edid.infoString),
            dpydyn.reply.edid.infoString);
    }
}

int
main(int argc, char **argv)
{
    struct NvKmsFreeDeviceParams fr;
    int fd, gpufd, verbose;
    unsigned int i, c;

    verbose = (argc > 1 && strcmp(argv[1], "-v") == 0);

    fd = open("/dev/nvidia-modeset", O_RDWR);
    if (fd < 0) {
        perror("open /dev/nvidia-modeset");
        return (2);
    }

    /* Keep the GPU attached for the whole run, as nvkmsprobe does. */
    gpufd = open("/dev/nvidia0", O_RDWR);
    if (gpufd < 0) {
        perror("open /dev/nvidia0");
        close(fd);
        return (2);
    }

    memset(&alloc, 0, sizeof (alloc));
    strncpy(alloc.request.versionString, NV_VERSION_STRING,
        sizeof (alloc.request.versionString) - 1);
    alloc.request.deviceId.rmDeviceId = 0;
    alloc.request.no3d = NV_TRUE;
    alloc.request.enableConsoleHotplugHandling = NV_TRUE;

    if (nvkms_call(fd, NVKMS_IOCTL_ALLOC_DEVICE, &alloc, sizeof (alloc),
        "alloc device") != 0 ||
        alloc.reply.status != NVKMS_ALLOC_DEVICE_STATUS_SUCCESS) {
        printf("alloc device failed, status %d\n", (int)alloc.reply.status);
        close(fd);
        close(gpufd);
        return (1);
    }
    printf("numHeads %u numDisps %u\n", (unsigned int)alloc.reply.numHeads,
        (unsigned int)alloc.reply.numDisps);

    for (i = 0; i < alloc.reply.numDisps && i < NVKMS_MAX_SUBDEVICES; i++) {
        NVDpyId dpyId;

        memset(&disp, 0, sizeof (disp));
        disp.request.deviceHandle = alloc.reply.deviceHandle;
        disp.request.dispHandle = alloc.reply.dispHandles[i];
        if (nvkms_call(fd, NVKMS_IOCTL_QUERY_DISP, &disp, sizeof (disp),
            "query disp") != 0) {
            continue;
        }
        printf("disp %u: validDpys 0x%08x bootDpys 0x%08x connectors %u\n", i,
            (unsigned int)nvDpyIdListToNvU32(disp.reply.validDpys),
            (unsigned int)nvDpyIdListToNvU32(disp.reply.bootDpys),
            (unsigned int)disp.reply.numConnectors);

        for (c = 0; c < disp.reply.numConnectors; c++) {
            memset(&conn, 0, sizeof (conn));
            conn.request.deviceHandle = alloc.reply.deviceHandle;
            conn.request.dispHandle = alloc.reply.dispHandles[i];
            conn.request.connectorHandle = disp.reply.connectorHandles[c];
            if (nvkms_call(fd, NVKMS_IOCTL_QUERY_CONNECTOR_STATIC_DATA, &conn,
                sizeof (conn), "query connector") != 0) {
                continue;
            }
            printf("  connector %u handle 0x%08x: type %s%u dpyId 0x%08x "
                "isDP %d signal %d physicalIndex %u\n", c,
                (unsigned int)disp.reply.connectorHandles[c],
                NvKmsConnectorTypeString(conn.reply.type),
                (unsigned int)conn.reply.typeIndex,
                (unsigned int)nvDpyIdToNvU32(conn.reply.dpyId),
                (int)conn.reply.isDP, (int)conn.reply.signalFormat,
                (unsigned int)conn.reply.physicalIndex);

            /* A DisplayPort connector can also hold dynamic (MST) dpys. */
            memset(&conndyn, 0, sizeof (conndyn));
            conndyn.request.deviceHandle = alloc.reply.deviceHandle;
            conndyn.request.dispHandle = alloc.reply.dispHandles[i];
            conndyn.request.connectorHandle = disp.reply.connectorHandles[c];
            if (nvkms_call(fd, NVKMS_IOCTL_QUERY_CONNECTOR_DYNAMIC_DATA,
                &conndyn, sizeof (conndyn), "query conn dynamic") == 0) {
                printf("    detectComplete %d dynamicDpys 0x%08x\n",
                    (int)conndyn.reply.detectComplete,
                    (unsigned int)nvDpyIdListToNvU32(
                        conndyn.reply.dynamicDpyIdList));
            }
        }

        FOR_ALL_DPY_IDS(dpyId, disp.reply.validDpys) {
            show_dpy(fd, alloc.reply.deviceHandle, alloc.reply.dispHandles[i],
                dpyId, verbose);
        }
    }

    memset(&fr, 0, sizeof (fr));
    fr.request.deviceHandle = alloc.reply.deviceHandle;
    (void) nvkms_call(fd, NVKMS_IOCTL_FREE_DEVICE, &fr, sizeof (fr),
        "free device");

    close(fd);
    close(gpufd);
    printf("done, %d failure(s)\n", nfail);
    return (nfail != 0);
}
