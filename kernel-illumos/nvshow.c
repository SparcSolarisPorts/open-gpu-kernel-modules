/*
 * nvshow: minimal NVKMS client that displays a solid white screen for 5 seconds.
 * This demonstrates the full display pipeline: surface allocation, mode setting,
 * and flipping to a framebuffer.
 *
 * Build (from the top of the repository, on the target):
 *
 *   gcc -m64 -Wall -o /tmp/nvshow kernel-illumos/nvshow.c \
 *     -Isrc/nvidia-modeset/interface -Isrc/common/unix/common/inc \
 *     -Isrc/common/sdk/nvidia/inc -Isrc/common/sdk/nvidia/inc/hw \
 *     -Isrc/common/inc -Ikernel-open/nvidia-modeset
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
#include "nvkms-api.h"
#include "nvkms-ioctl.h"
#include "nvUnixVersion.h"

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

int
main(void)
{
    static struct NvKmsAllocDeviceParams alloc;
    static struct NvKmsQueryDispParams disp;
    struct NvKmsGrabOwnershipParams grab;
    struct NvKmsRegisterSurfaceParams reg;
    struct NvKmsSetModeParams mode;
    struct NvKmsFreeDeviceParams fr;
    int fd, gpufd;
    void *fb;
    size_t fbsize;
    NvU32 width, height, pitch;

    fd = open("/dev/nvidia-modeset", O_RDWR);
    if (fd < 0) {
        perror("open /dev/nvidia-modeset");
        return 2;
    }

    gpufd = open("/dev/nvidia0", O_RDWR);
    if (gpufd < 0) {
        perror("open /dev/nvidia0");
        close(fd);
        return 2;
    }

    printf("Allocating device...\n");
    memset(&alloc, 0, sizeof(alloc));
    strncpy(alloc.request.versionString, NV_VERSION_STRING,
        sizeof(alloc.request.versionString) - 1);
    alloc.request.deviceId.rmDeviceId = 0;
    alloc.request.no3d = NV_TRUE;

    if (nvkms_call(fd, NVKMS_IOCTL_ALLOC_DEVICE, &alloc, sizeof(alloc),
        "alloc device") != 0 ||
        alloc.reply.status != NVKMS_ALLOC_DEVICE_STATUS_SUCCESS) {
        printf("Failed to allocate device\n");
        close(fd);
        close(gpufd);
        return 1;
    }

    printf("Querying display...\n");
    memset(&disp, 0, sizeof(disp));
    disp.request.deviceHandle = alloc.reply.deviceHandle;
    disp.request.dispHandle = alloc.reply.dispHandles[0];

    if (nvkms_call(fd, NVKMS_IOCTL_QUERY_DISP, &disp, sizeof(disp),
        "query disp") != 0) {
        goto cleanup;
    }

    /* Use 1920x1080 as a safe default if we can't get mode info */
    width = 1920;
    height = 1080;
    pitch = width * 4;  /* ARGB8888 */
    pitch = (pitch + 255) & ~255;  /* 256-byte aligned */

    printf("Using mode: %ux%u, pitch %u\n", width, height, pitch);

    /* Allocate framebuffer */
    fbsize = pitch * height;
    fb = mmap(NULL, fbsize, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANON, -1, 0);
    if (fb == MAP_FAILED) {
        perror("mmap framebuffer");
        goto cleanup;
    }

    /* Fill with white */
    printf("Filling framebuffer with white...\n");
    memset(fb, 0xFF, fbsize);

    printf("Grabbing ownership...\n");
    memset(&grab, 0, sizeof(grab));
    grab.request.deviceHandle = alloc.reply.deviceHandle;

    if (nvkms_call(fd, NVKMS_IOCTL_GRAB_OWNERSHIP, &grab, sizeof(grab),
        "grab ownership") != 0) {
        munmap(fb, fbsize);
        goto cleanup;
    }

    printf("Registering surface...\n");
    memset(&reg, 0, sizeof(reg));
    reg.request.deviceHandle = alloc.reply.deviceHandle;
    reg.request.useFd = NV_FALSE;
    reg.request.noDisplayHardwareAccess = NV_TRUE;

    reg.request.planes[0].pitch = pitch;
    reg.request.planes[0].rmObjectSizeInBytes = fbsize;
    reg.request.planes[0].u.sysAddr = (NvU64)(NvUPtr)fb;

    reg.request.format = NvKmsSurfaceMemoryFormatA8R8G8B8;
    reg.request.layout = NvKmsSurfaceMemoryLayoutPitch;

    reg.request.widthInPixels = width;
    reg.request.heightInPixels = height;

    if (nvkms_call(fd, NVKMS_IOCTL_REGISTER_SURFACE, &reg, sizeof(reg),
        "register surface") != 0 || reg.reply.surfaceHandle == 0) {
        printf("Failed to register surface: status 0x%x\n",
            (unsigned)reg.reply.status);
        munmap(fb, fbsize);
        goto cleanup;
    }

    printf("Surface registered: handle 0x%x\n",
        (unsigned)reg.reply.surfaceHandle);

    /*
     * Set mode - keep the current mode but flip to our white surface.
     * This is intentionally minimal - we're not changing resolution or timing.
     */
    printf("Setting mode...\n");
    memset(&mode, 0, sizeof(mode));
    mode.request.deviceHandle = alloc.reply.deviceHandle;
    mode.request.requestedDispsBitMask = 1;  /* disp 0 */

    mode.request.disp[0].requestedDispsBitMask = 1;
    mode.request.disp[0].requestedHeadsBitMask = 1;  /* head 0 */

    /* Use the boot display */
    mode.request.disp[0].head[0].dpyIdList =
        disp.reply.bootDpys;

    /* Keep the current mode (this is a flip, not a full modeset) */
    mode.request.disp[0].head[0].modeSetConfig.bpc = NVKMS_BPC_UNSPECIFIED;

    /* Flip to our surface */
    mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].surface.handle[0] =
        reg.reply.surfaceHandle;
    mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].surface.format =
        NvKmsSurfaceMemoryFormatA8R8G8B8;
    mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].surface.layout =
        NvKmsSurfaceMemoryLayoutPitch;

    mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].sizeIn.width = width;
    mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].sizeIn.height = height;
    mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].sizeOut.width = width;
    mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].sizeOut.height = height;

    mode.request.disp[0].head[0].flip.layer[NVKMS_MAIN_LAYER].compositionParams.compMode =
        NVKMS_COMPOSITION_BLENDING_MODE_OPAQUE;

    if (nvkms_call(fd, NVKMS_IOCTL_SET_MODE, &mode, sizeof(mode),
        "set mode") != 0) {
        printf("SET_MODE ioctl failed\n");
        munmap(fb, fbsize);
        goto cleanup;
    }

    if (mode.reply.status != NVKMS_SET_MODE_STATUS_SUCCESS) {
        printf("SET_MODE failed: status %d\n", mode.reply.status);
        munmap(fb, fbsize);
        goto cleanup;
    }

    printf("SUCCESS! White screen should be visible.\n");
    printf("Sleeping for 5 seconds...\n");
    sleep(5);

    printf("Releasing ownership to restore console...\n");
    {
        struct NvKmsReleaseOwnershipParams release;
        memset(&release, 0, sizeof(release));
        release.request.deviceHandle = alloc.reply.deviceHandle;
        nvkms_call(fd, NVKMS_IOCTL_RELEASE_OWNERSHIP, &release,
            sizeof(release), "release ownership");
    }

    munmap(fb, fbsize);

cleanup:
    memset(&fr, 0, sizeof(fr));
    fr.request.deviceHandle = alloc.reply.deviceHandle;
    nvkms_call(fd, NVKMS_IOCTL_FREE_DEVICE, &fr, sizeof(fr), "free device");

    close(fd);
    close(gpufd);
    printf("done, %d failure(s)\n", nfail);
    return (nfail != 0);
}
