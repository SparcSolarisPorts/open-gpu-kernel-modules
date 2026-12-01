/*
 * nvsurface: first real modeset probe. It proves the userspace surface path
 * that the X driver will need:
 *
 *   1. allocate NV01_MEMORY_SYSTEM_OS_DESCRIPTOR over a userspace buffer,
 *   2. export that RM object to a second /dev/nvidiactl fd with
 *      NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD (0x3d05),
 *   3. NVKMS_IOCTL_REGISTER_SURFACE with useFd = NV_TRUE and that fd,
 *   4. NVKMS_IOCTL_SET_MODE for 1280x720 progressive on the Samsung HDMI
 *      display (dpy 0x1000), which the EDID probe already parsed.
 *
 * The export control is a CPU-side method, so no GSP byte swap applies. The
 * 1920x1080 timing from the same EDID is interlaced and NVKMS rejects
 * interlaced modes, so this uses the progressive 1280x720 timing instead.
 *
 * Build (from the top of the repository, on the target):
 *
 *   gcc -m64 -Wall -o /tmp/nvsurface kernel-illumos/nvsurface.c \
 *     -Isrc/nvidia-modeset/interface -Isrc/common/unix/common/inc \
 *     -Isrc/common/sdk/nvidia/inc -Isrc/common/sdk/nvidia/inc/hw \
 *     -Isrc/nvidia/arch/nvalloc/unix/include \
 *     -Isrc/nvidia/arch/nvalloc/common/inc -Isrc/common/inc \
 *     -Ikernel-open/nvidia-modeset
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/mman.h>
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
#include <nvstatus.h>
#include <nvos.h>
#include <nv-ioctl.h>
#include <nv_escape.h>
#include <class/cl0000.h>
#include <class/cl0080.h>
#include <class/cl0071.h>
#include <ctrl/ctrl0000/ctrl0000gpu.h>
#include <ctrl/ctrl0000/ctrl0000unix.h>

#include "nvkms-api.h"
#include "nvkms-ioctl.h"
#include "nvUnixVersion.h"
#include "nv_dpy_id.h"

#define NVS_H_DEVICE 0xde100001U
#define NVS_H_MEMORY 0xde100002U

/* The Samsung HDMI connector from the display probe. */
#define NVS_HDMI_DPY 0x00001000U

#define NVS_WIDTH  1280U
#define NVS_HEIGHT 720U

#define NVP_IOWR(nr, size)                                          \
    (0xc0000000U | ((unsigned int)(size) << 16) |                   \
     ((unsigned int)NV_IOCTL_MAGIC << 8) | (unsigned int)(nr))

#define NVKP_IOWR \
    (0xc0000000U | ((unsigned int)sizeof (struct NvKmsIoctlParams) << 16) | \
     ((unsigned int)NVKMS_IOCTL_MAGIC << 8) | (unsigned int)NVKMS_IOCTL_CMD)

/* Bit positions from nvos.h, written out so this file needs no DRF macros. */
#define NVS_ATTR_LOCATION_PCI        (0x1U << 25)   /* 26:25 = 1 */
#define NVS_ATTR_FORMAT_PITCH        (0x0U << 16)   /* 17:16 = 0 */
#define NVS_ATTR_COHERENCY_WRITEBACK (0x5U << 29)   /* 31:29 = 5 */
#define NVS_ATTR2_GPU_CACHEABLE_NO   (0x2U << 2)    /* 3:2 = 2 */
#define NVS_ATTR2_ISO_YES            (0x1U << 18)   /* 18:18 = 1 */

static int nfail;

static int
rm_ioctl_call(int fd, unsigned int nr, void *p, size_t size, const char *what)
{
    int rc = ioctl(fd, (int)NVP_IOWR(nr, size), p);
    int e = errno;

    if (rc != 0) {
        printf("%-26s ioctl failed: errno %d (%s)\n", what, e, strerror(e));
        nfail++;
    }
    return (rc);
}

static int
rm_control(int fd, NvHandle hClient, NvHandle hObject, NvU32 cmd,
    void *params, NvU32 size, const char *what)
{
    NVOS54_PARAMETERS c;

    memset(&c, 0, sizeof (c));
    c.hClient = hClient;
    c.hObject = hObject;
    c.cmd = cmd;
    c.params = NV_PTR_TO_NvP64(params);
    c.paramsSize = size;
    if (rm_ioctl_call(fd, NV_ESC_RM_CONTROL, &c, sizeof (c), what) != 0)
        return (-1);
    printf("%-26s rm status 0x%08x\n", what, (unsigned int)c.status);
    if (c.status != NV_OK)
        nfail++;
    return (c.status == NV_OK ? 0 : -1);
}

static int
rm_alloc(int fd, NvHandle hClient, NvHandle hParent, NvHandle hNew,
    NvU32 hClass, void *params, NvU32 size, const char *what)
{
    NVOS21_PARAMETERS a;

    memset(&a, 0, sizeof (a));
    a.hRoot = hClient;
    a.hObjectParent = hParent;
    a.hObjectNew = hNew;
    a.hClass = hClass;
    a.pAllocParms = NV_PTR_TO_NvP64(params);
    a.paramsSize = size;
    if (rm_ioctl_call(fd, NV_ESC_RM_ALLOC, &a, sizeof (a), what) != 0)
        return (-1);
    printf("%-26s rm status 0x%08x\n", what, (unsigned int)a.status);
    if (a.status != NV_OK)
        nfail++;
    return (a.status == NV_OK ? 0 : -1);
}

static int
nvkms_call(int fd, NvU32 cmd, void *params, size_t size, const char *what)
{
    struct NvKmsIoctlParams p;

    memset(&p, 0, sizeof (p));
    p.cmd = cmd;
    p.size = (NvU32)size;
    p.address = (NvU64)(NvUPtr)params;

    if (ioctl(fd, (int)NVKP_IOWR, &p) != 0) {
        printf("%-26s ioctl failed: errno %d (%s)\n", what, errno,
            strerror(errno));
        nfail++;
        return (-1);
    }
    return (0);
}

/*
 * 1280x720@60 from the Samsung EDID (CEA format 4): 74.25 MHz, htotal 1650,
 * vtotal 750, positive sync, progressive. RRx1k is computed from the totals
 * rather than taken from the rounded EDID value.
 */
static void
fill_mode(struct NvKmsMode *mode)
{
    memset(mode, 0, sizeof (*mode));
    mode->timings.pixelClockHz = 74250000ULL;
    mode->timings.hVisible = 1280;
    mode->timings.hSyncStart = 1390;
    mode->timings.hSyncEnd = 1430;
    mode->timings.hTotal = 1650;
    mode->timings.vVisible = 720;
    mode->timings.vSyncStart = 725;
    mode->timings.vSyncEnd = 730;
    mode->timings.vTotal = 750;
    mode->timings.RRx1k = (NvU32)((74250000ULL * 1000ULL) / (1650ULL * 750ULL));
    mode->timings.sizeMM.w = 160;
    mode->timings.sizeMM.h = 90;
    mode->timings.hSyncPos = NV_TRUE;
    mode->timings.vSyncPos = NV_TRUE;
    strncpy(mode->name, "1280x720", sizeof (mode->name) - 1);
}

int
main(void)
{
    static struct NvKmsAllocDeviceParams alloc;
    static struct NvKmsRegisterSurfaceParams reg;
    static struct NvKmsSetModeParams mode;
    struct NvKmsGrabOwnershipParams grab;
    struct NvKmsFreeDeviceParams fr;
    NV0000_ALLOC_PARAMETERS ap;
    NVOS21_PARAMETERS root;
    NV0000_CTRL_GPU_GET_PROBED_IDS_PARAMS probed;
    NV0000_CTRL_GPU_ATTACH_IDS_PARAMS at;
    NV0080_ALLOC_PARAMETERS dev;
    NV_OS_DESC_MEMORY_ALLOCATION_PARAMS mem;
    NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TO_FD_PARAMS exp;
    int ctl, exportfd, kms;
    NvHandle hClient = 0;
    void *fb = NULL;
    NvU32 pitch, fbsize;
    unsigned int i;

    ctl = open("/dev/nvidiactl", O_RDWR);
    if (ctl < 0) {
        perror("open /dev/nvidiactl");
        return (2);
    }

    /* A second control fd is the export target. It must stay open. */
    exportfd = open("/dev/nvidiactl", O_RDWR);
    if (exportfd < 0) {
        perror("open /dev/nvidiactl (export)");
        return (2);
    }

    kms = open("/dev/nvidia-modeset", O_RDWR);
    if (kms < 0) {
        perror("open /dev/nvidia-modeset");
        return (2);
    }

    memset(&ap, 0, sizeof (ap));
    ap.processID = (NvU32)getpid();
    memset(&root, 0, sizeof (root));
    root.hClass = NV01_ROOT;
    root.pAllocParms = NV_PTR_TO_NvP64(&ap);
    root.paramsSize = sizeof (ap);
    if (rm_ioctl_call(ctl, NV_ESC_RM_ALLOC, &root, sizeof (root),
        "alloc root") != 0)
        goto done;
    printf("%-26s rm status 0x%08x, hClient 0x%08x\n", "alloc root",
        (unsigned int)root.status, (unsigned int)ap.hClient);
    hClient = (ap.hClient != 0) ? ap.hClient : root.hObjectNew;
    if (root.status != NV_OK || hClient == 0) {
        nfail++;
        goto done;
    }

    memset(&probed, 0, sizeof (probed));
    if (rm_control(ctl, hClient, hClient, NV0000_CTRL_CMD_GPU_GET_PROBED_IDS,
        &probed, sizeof (probed), "get probed ids") != 0)
        goto done;
    printf("probed gpu id 0x%08x\n", (unsigned int)probed.gpuIds[0]);

    memset(&at, 0, sizeof (at));
    at.gpuIds[0] = probed.gpuIds[0];
    for (i = 1; i < NV0000_CTRL_GPU_MAX_PROBED_GPUS; i++)
        at.gpuIds[i] = NV0000_CTRL_GPU_INVALID_ID;
    if (rm_control(ctl, hClient, hClient, NV0000_CTRL_CMD_GPU_ATTACH_IDS,
        &at, sizeof (at), "attach gpu id") != 0)
        goto done;

    memset(&dev, 0, sizeof (dev));
    dev.deviceId = 0;
    if (rm_alloc(ctl, hClient, hClient, NVS_H_DEVICE, NV01_DEVICE_0,
        &dev, sizeof (dev), "alloc device") != 0)
        goto done;

    pitch = (NVS_WIDTH * 4U + 255U) & ~255U;
    fbsize = pitch * NVS_HEIGHT;
    fb = mmap(NULL, fbsize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON,
        -1, 0);
    if (fb == MAP_FAILED) {
        perror("mmap framebuffer");
        fb = NULL;
        nfail++;
        goto done;
    }
    memset(fb, 0xff, fbsize);
    printf("framebuffer %u bytes at %p, pitch %u\n", fbsize, fb, pitch);

    memset(&mem, 0, sizeof (mem));
    mem.type = NVOS32_TYPE_PRIMARY;
    mem.flags = NVOS32_ALLOC_FLAGS_MAP_NOT_REQUIRED;
    mem.attr = NVS_ATTR_LOCATION_PCI | NVS_ATTR_FORMAT_PITCH |
        NVS_ATTR_COHERENCY_WRITEBACK;
    mem.attr2 = NVS_ATTR2_GPU_CACHEABLE_NO | NVS_ATTR2_ISO_YES;
    mem.descriptor = NV_PTR_TO_NvP64(fb);
    mem.limit = (NvU64)fbsize - 1;
    mem.descriptorType = NVOS32_DESCRIPTOR_TYPE_VIRTUAL_ADDRESS;
    if (rm_alloc(ctl, hClient, NVS_H_DEVICE, NVS_H_MEMORY,
        NV01_MEMORY_SYSTEM_OS_DESCRIPTOR, &mem, sizeof (mem),
        "alloc os descriptor") != 0)
        goto done;

    memset(&exp, 0, sizeof (exp));
    exp.object.type = NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TYPE_RM;
    exp.object.data.rmObject.hDevice = NVS_H_DEVICE;
    exp.object.data.rmObject.hParent = NVS_H_DEVICE;
    exp.object.data.rmObject.hObject = NVS_H_MEMORY;
    exp.fd = exportfd;
    exp.flags = NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TO_FD_FLAGS_EMPTY_FD_FALSE;
    if (rm_control(ctl, hClient, hClient,
        NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD, &exp, sizeof (exp),
        "export object to fd") != 0)
        goto done;
    printf("exported memory object to fd %d\n", exportfd);

    memset(&alloc, 0, sizeof (alloc));
    strncpy(alloc.request.versionString, NV_VERSION_STRING,
        sizeof (alloc.request.versionString) - 1);
    alloc.request.deviceId.rmDeviceId = 0;
    alloc.request.no3d = NV_TRUE;
    if (nvkms_call(kms, NVKMS_IOCTL_ALLOC_DEVICE, &alloc, sizeof (alloc),
        "nvkms alloc device") != 0 ||
        alloc.reply.status != NVKMS_ALLOC_DEVICE_STATUS_SUCCESS) {
        printf("nvkms alloc device status %d\n", (int)alloc.reply.status);
        nfail++;
        goto done;
    }
    printf("nvkms device handle %u, disp handle %u\n",
        (unsigned int)alloc.reply.deviceHandle,
        (unsigned int)alloc.reply.dispHandles[0]);

    memset(&grab, 0, sizeof (grab));
    grab.request.deviceHandle = alloc.reply.deviceHandle;
    if (nvkms_call(kms, NVKMS_IOCTL_GRAB_OWNERSHIP, &grab, sizeof (grab),
        "grab ownership") != 0)
        goto done;

    memset(&reg, 0, sizeof (reg));
    reg.request.deviceHandle = alloc.reply.deviceHandle;
    reg.request.useFd = NV_TRUE;
    reg.request.planes[0].u.fd = exportfd;
    reg.request.planes[0].pitch = pitch;
    reg.request.planes[0].rmObjectSizeInBytes = fbsize;
    reg.request.widthInPixels = NVS_WIDTH;
    reg.request.heightInPixels = NVS_HEIGHT;
    reg.request.layout = NvKmsSurfaceMemoryLayoutPitch;
    reg.request.format = NvKmsSurfaceMemoryFormatA8R8G8B8;
    reg.request.noDisplayCaching = NV_TRUE;
    reg.request.isoType = NVKMS_MEMORY_ISO;
    if (nvkms_call(kms, NVKMS_IOCTL_REGISTER_SURFACE, &reg, sizeof (reg),
        "register surface") != 0)
        goto done;
    printf("registered surface handle %u\n",
        (unsigned int)reg.reply.surfaceHandle);
    if (reg.reply.surfaceHandle == 0) {
        printf("register surface returned no handle\n");
        nfail++;
        goto done;
    }

    memset(&mode, 0, sizeof (mode));
    mode.request.deviceHandle = alloc.reply.deviceHandle;
    mode.request.commit = NV_TRUE;
    mode.request.requestedDispsBitMask = 1U;
    mode.request.disp[0].requestedHeadsBitMask = 1U;
    mode.request.disp[0].head[0].dpyIdList =
        nvAddDpyIdToEmptyDpyIdList(nvNvU32ToDpyId(NVS_HDMI_DPY));
    fill_mode(&mode.request.disp[0].head[0].mode);
    mode.request.disp[0].head[0].modeValidationParams.overrides =
        NVKMS_MODE_VALIDATION_ALLOW_NON_EDID_MODES |
        NVKMS_MODE_VALIDATION_NO_TOTAL_SIZE_CHECK;
    mode.request.disp[0].head[0].flip.layer[0].surface.specified = NV_TRUE;
    mode.request.disp[0].head[0].flip.layer[0].surface.handle[0] =
        reg.reply.surfaceHandle;
    mode.request.disp[0].head[0].flip.layer[0].minPresentInterval = 1;

    if (nvkms_call(kms, NVKMS_IOCTL_SET_MODE, &mode, sizeof (mode),
        "set mode") != 0)
        goto done;
    printf("set mode status %d, head 0 status %d\n",
        (int)mode.reply.status,
        (int)mode.reply.disp[0].head[0].status);
    if (mode.reply.status != NVKMS_SET_MODE_STATUS_SUCCESS)
        nfail++;

done:
    if (alloc.reply.deviceHandle != 0) {
        memset(&fr, 0, sizeof (fr));
        fr.request.deviceHandle = alloc.reply.deviceHandle;
        (void) nvkms_call(kms, NVKMS_IOCTL_FREE_DEVICE, &fr, sizeof (fr),
            "free device");
    }
    if (hClient != 0) {
        NVOS00_PARAMETERS f;

        memset(&f, 0, sizeof (f));
        f.hRoot = hClient;
        f.hObjectParent = hClient;
        f.hObjectOld = hClient;
        (void) rm_ioctl_call(ctl, NV_ESC_RM_FREE, &f, sizeof (f), "free root");
    }
    if (fb != NULL)
        munmap(fb, fbsize);
    close(kms);
    close(exportfd);
    close(ctl);

    printf("%s (%d failure%s)\n", nfail ? "FAILED" : "passed", nfail,
        nfail == 1 ? "" : "s");
    return (nfail ? 1 : 0);
}
