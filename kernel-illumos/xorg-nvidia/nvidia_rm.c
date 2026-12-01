/*
 * nvidia_rm.c - vidmem scanout buffer through the RM (see nvidia_rm.h).
 *
 * Same RM call sequence as kernel-illumos/nvsurface.c, with the memory object
 * in video memory (NV01_MEMORY_LOCAL_USER) because NVKMS requires scanout
 * surfaces to live there.
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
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
#include <class/cl0040.h>
#include <ctrl/ctrl0000/ctrl0000gpu.h>
#include <ctrl/ctrl0000/ctrl0000unix.h>

#include "nvidia_rm.h"

#define NVRM_H_DEVICE  0xde100001U
#define NVRM_H_MEMORY  0xde100002U
#define NVRM_HEAP_OWNER 0x4e564458U     /* 'NVDX' */
#define NVRM_ALIGNMENT  0x10000U        /* 64 KB: >= SPARC 8 KB MMU page */

#define NVP_IOWR(nr, size)                                          \
    (0xc0000000U | ((unsigned int)(size) << 16) |                   \
     ((unsigned int)NV_IOCTL_MAGIC << 8) | (unsigned int)(nr))

/* NV_ESC_RM_MAP_MEMORY takes the parameters followed by the fd to map. */
typedef struct {
    NVOS33_PARAMETERS params;
    int fd;
} nvrm_map_params_t;

#define FAIL(f, ...) \
    do { snprintf((f)->err, sizeof((f)->err), __VA_ARGS__); goto fail; } while (0)

static int
rm_ioctl(int fd, unsigned int nr, void *p, size_t size)
{
    return ioctl(fd, (int)NVP_IOWR(nr, size), p);
}

static int
rm_control(NVRmFb *f, NvHandle hObject, NvU32 cmd, void *params, NvU32 size,
    const char *what)
{
    NVOS54_PARAMETERS c;

    memset(&c, 0, sizeof (c));
    c.hClient = f->hClient;
    c.hObject = hObject;
    c.cmd = cmd;
    c.params = NV_PTR_TO_NvP64(params);
    c.paramsSize = size;
    if (rm_ioctl(f->ctl_fd, NV_ESC_RM_CONTROL, &c, sizeof (c)) != 0) {
        snprintf(f->err, sizeof (f->err), "%s: ioctl errno %d (%s)", what,
            errno, strerror(errno));
        return -1;
    }
    if (c.status != NV_OK) {
        snprintf(f->err, sizeof (f->err), "%s: rm status 0x%08x", what,
            (unsigned int)c.status);
        return -1;
    }
    return 0;
}

static int
rm_alloc(NVRmFb *f, NvHandle hParent, NvHandle hNew, NvU32 hClass,
    void *params, NvU32 size, const char *what, NvU32 *status)
{
    NVOS21_PARAMETERS a;

    memset(&a, 0, sizeof (a));
    a.hRoot = f->hClient;
    a.hObjectParent = hParent;
    a.hObjectNew = hNew;
    a.hClass = hClass;
    a.pAllocParms = NV_PTR_TO_NvP64(params);
    a.paramsSize = size;
    if (rm_ioctl(f->ctl_fd, NV_ESC_RM_ALLOC, &a, sizeof (a)) != 0) {
        snprintf(f->err, sizeof (f->err), "%s: ioctl errno %d (%s)", what,
            errno, strerror(errno));
        return -1;
    }
    if (status != NULL)
        *status = a.status;
    if (a.status != NV_OK) {
        snprintf(f->err, sizeof (f->err), "%s: rm status 0x%08x", what,
            (unsigned int)a.status);
        return -1;
    }
    return 0;
}

static int
alloc_vidmem(NVRmFb *f, size_t size)
{
    NV_MEMORY_ALLOCATION_PARAMS mem;
    static const NvU32 physicality[2] = {
        NVOS32_ATTR_PHYSICALITY_CONTIGUOUS,
        NVOS32_ATTR_PHYSICALITY_NONCONTIGUOUS,
    };
    char first[sizeof (f->err)];
    int i;

    for (i = 0; i < 2; i++) {
        memset(&mem, 0, sizeof (mem));
        mem.owner = NVRM_HEAP_OWNER;
        mem.type = NVOS32_TYPE_IMAGE;
        mem.flags = NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE |
            NVOS32_ALLOC_FLAGS_FORCE_MEM_GROWS_DOWN;
        mem.attr = NVOS32_ATTR_LOCATION_VIDMEM | physicality[i] |
            NVOS32_ATTR_FORMAT_PITCH;
        mem.attr2 = NVOS32_ATTR2_GPU_CACHEABLE_DEFAULT | NVOS32_ATTR2_ISO_YES;
        mem.size = size;
        mem.alignment = NVRM_ALIGNMENT;
        if (rm_alloc(f, NVRM_H_DEVICE, NVRM_H_MEMORY, NV01_MEMORY_LOCAL_USER,
            &mem, sizeof (mem), "alloc vidmem", NULL) == 0)
            return 0;
        if (i == 0)
            memcpy(first, f->err, sizeof (first));
    }
    /* Report the contiguous attempt too; it is the one that usually matters. */
    {
        char both[sizeof (f->err)];

        snprintf(both, sizeof (both), "%.90s; then noncontiguous: %.90s",
            first, f->err);
        memcpy(f->err, both, sizeof (f->err));
    }
    return -1;
}

int
NVRmFbCreate(NVRmFb *f, size_t size)
{
    NV0000_ALLOC_PARAMETERS ap;
    NVOS21_PARAMETERS root;
    NV0000_CTRL_GPU_GET_PROBED_IDS_PARAMS probed;
    NV0000_CTRL_GPU_ATTACH_IDS_PARAMS at;
    NV0080_ALLOC_PARAMETERS dev;
    NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TO_FD_PARAMS exp;
    nvrm_map_params_t m;
    off_t off;
    unsigned int i;
    /*
     * The CPU mapping goes through devmap, which on SPARC works in 8 KB MMU
     * pages and rejects ranges that are not a multiple of that. Round the
     * allocation up to the 64 KB GPU big page so both sides are aligned.
     */
    size_t asize = (size + (NVRM_ALIGNMENT - 1)) & ~((size_t)NVRM_ALIGNMENT - 1);

    memset(f, 0, sizeof (*f));
    f->active = 1;
    f->ctl_fd = -1;
    f->map_fd = -1;
    f->export_fd = -1;
    f->size = asize;

    f->stage = "open /dev/nvidiactl";
    f->ctl_fd = open("/dev/nvidiactl", O_RDWR);
    if (f->ctl_fd < 0)
        FAIL(f, "open /dev/nvidiactl: %s", strerror(errno));
    /* The export target must be a different open instance from ctl_fd. */
    f->export_fd = open("/dev/nvidiactl", O_RDWR);
    if (f->export_fd < 0)
        FAIL(f, "open /dev/nvidiactl (export): %s", strerror(errno));

    /*
     * Video memory is a BAR mapping, so the kernel resolves the mapping fd as
     * a GPU node instance (not the control node). Each mapping needs its own
     * open instance.
     */
    f->map_fd = open("/dev/nvidia0", O_RDWR);
    if (f->map_fd < 0)
        FAIL(f, "open /dev/nvidia0 (map): %s", strerror(errno));

    f->stage = "alloc root client";
    memset(&ap, 0, sizeof (ap));
    ap.processID = (NvU32)getpid();
    memset(&root, 0, sizeof (root));
    root.hClass = NV01_ROOT;
    root.pAllocParms = NV_PTR_TO_NvP64(&ap);
    root.paramsSize = sizeof (ap);
    if (rm_ioctl(f->ctl_fd, NV_ESC_RM_ALLOC, &root, sizeof (root)) != 0)
        FAIL(f, "alloc root: ioctl errno %d (%s)", errno, strerror(errno));
    if (root.status != NV_OK)
        FAIL(f, "alloc root: rm status 0x%08x", (unsigned int)root.status);
    f->hClient = (ap.hClient != 0) ? ap.hClient : root.hObjectNew;
    if (f->hClient == 0)
        FAIL(f, "alloc root returned no client handle");

    f->stage = "get probed ids / attach / alloc device";
    memset(&probed, 0, sizeof (probed));
    if (rm_control(f, f->hClient, NV0000_CTRL_CMD_GPU_GET_PROBED_IDS,
        &probed, sizeof (probed), "get probed ids") != 0)
        goto fail;

    memset(&at, 0, sizeof (at));
    at.gpuIds[0] = probed.gpuIds[0];
    for (i = 1; i < NV0000_CTRL_GPU_MAX_PROBED_GPUS; i++)
        at.gpuIds[i] = NV0000_CTRL_GPU_INVALID_ID;
    if (rm_control(f, f->hClient, NV0000_CTRL_CMD_GPU_ATTACH_IDS, &at,
        sizeof (at), "attach gpu id") != 0)
        goto fail;

    f->hDevice = NVRM_H_DEVICE;
    memset(&dev, 0, sizeof (dev));
    dev.deviceId = 0;
    if (rm_alloc(f, f->hClient, f->hDevice, NV01_DEVICE_0, &dev,
        sizeof (dev), "alloc device", NULL) != 0)
        goto fail;

    f->hMemory = NVRM_H_MEMORY;
    f->stage = "alloc vidmem";
    if (alloc_vidmem(f, asize) != 0)
        goto fail;

    /* CPU mapping through the RM, then mmap on the same fd. */
    f->stage = "NV_ESC_RM_MAP_MEMORY";
    memset(&m, 0, sizeof (m));
    m.params.hClient = f->hClient;
    m.params.hDevice = f->hDevice;
    m.params.hMemory = f->hMemory;
    m.params.offset = 0;
    m.params.length = asize;
    /*
     * Unprivileged RM clients must not request MEM_SPACE_USER
     * (rmapiValidateKernelMapping returns NV_ERR_INVALID_FLAGS); the
     * mmap context created by the ioctl provides the user mapping.
     */
    m.params.flags = 0;
    m.fd = f->map_fd;
    if (rm_ioctl(f->ctl_fd, NV_ESC_RM_MAP_MEMORY, &m, sizeof (m)) != 0)
        FAIL(f, "map memory: ioctl errno %d (%s)", errno, strerror(errno));
    if (m.params.status != NV_OK)
        FAIL(f, "map memory: rm status 0x%08x", (unsigned int)m.params.status);

    f->stage = "mmap vidmem";
    /*
     * The Solaris devmap path treats the mmap offset as an offset into the
     * mapping the RM just set up (nv_devmap_devmem), so it must be 0. The
     * linear address the RM returned is only useful in messages.
     */
    off = (off_t)(NvUPtr)NvP64_VALUE(m.params.pLinearAddress);
    f->map = mmap(NULL, asize, PROT_READ | PROT_WRITE, MAP_SHARED, f->map_fd,
        0);
    if (f->map == MAP_FAILED) {
        int e = errno;

        f->map = NULL;
        FAIL(f, "mmap vidmem len 0x%llx offset 0 (rm linear 0x%llx): %s",
            (unsigned long long)asize, (unsigned long long)off, strerror(e));
    }

    f->stage = "export object to fd";
    memset(&exp, 0, sizeof (exp));
    exp.object.type = NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TYPE_RM;
    exp.object.data.rmObject.hDevice = f->hDevice;
    exp.object.data.rmObject.hParent = f->hDevice;
    exp.object.data.rmObject.hObject = f->hMemory;
    exp.fd = f->export_fd;
    exp.flags = NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TO_FD_FLAGS_EMPTY_FD_FALSE;
    if (rm_control(f, f->hClient, NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD,
        &exp, sizeof (exp), "export object to fd") != 0)
        goto fail;

    return 0;

fail:
    {
        char keep[sizeof (f->err)];
        const char *stage = (f->stage != NULL) ? f->stage : "?";
        int saved_errno = errno;

        /* Never hand back an empty reason. */
        if (f->err[0] == '\0')
            snprintf(f->err, sizeof (f->err),
                "failed at stage '%s' (errno %d: %s), no reason recorded",
                stage, saved_errno, strerror(saved_errno));
        memcpy(keep, f->err, sizeof (keep));
        /* stderr ends up in the file Xorg's stdout/stderr is redirected to. */
        fprintf(stderr, "nvidia_rm: stage '%s': %s\n", stage, keep);
        NVRmFbDestroy(f);
        memcpy(f->err, keep, sizeof (keep));
    }
    return -1;
}

void
NVRmFbDestroy(NVRmFb *f)
{
    if (!f->active)
        return;

    if (f->map != NULL) {
        munmap(f->map, f->size);
        f->map = NULL;
    }
    if (f->hClient != 0 && f->ctl_fd >= 0) {
        NVOS00_PARAMETERS fr;

        /* Freeing the client frees the device, memory and mappings. */
        memset(&fr, 0, sizeof (fr));
        fr.hRoot = f->hClient;
        fr.hObjectParent = f->hClient;
        fr.hObjectOld = f->hClient;
        (void) rm_ioctl(f->ctl_fd, NV_ESC_RM_FREE, &fr, sizeof (fr));
    }
    if (f->export_fd >= 0)
        close(f->export_fd);
    if (f->map_fd >= 0)
        close(f->map_fd);
    if (f->ctl_fd >= 0)
        close(f->ctl_fd);
    f->export_fd = -1;
    f->map_fd = -1;
    f->ctl_fd = -1;
    f->hClient = 0;
    f->active = 0;
}
