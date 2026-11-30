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
        return FALSE;
    }

    /* Open nvidia0 to keep GPU active */
    pNv->gpu_fd = open("/dev/nvidia0", O_RDWR);
    if (pNv->gpu_fd < 0) {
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

    return TRUE;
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
