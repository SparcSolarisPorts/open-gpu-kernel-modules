/*
 * nvidia_rm.h - RM client helper for the X driver.
 *
 * Allocates a video-memory scanout buffer through /dev/nvidiactl, maps it
 * into the process and exports it to a second control fd so that NVKMS can
 * register it as a surface. This file deliberately includes no Xorg headers.
 */

#ifndef _NVIDIA_RM_H_
#define _NVIDIA_RM_H_

#include <stddef.h>
#include <nvtypes.h>

typedef struct {
    int active;        /* set once NVRmFbCreate has started */
    int ctl_fd;        /* RM client fd (ioctls only) */
    int map_fd;        /* /dev/nvidia0 instance carrying the CPU mapping */
    int export_fd;     /* export target, handed to NVKMS REGISTER_SURFACE */
    NvU32 hClient;
    NvU32 hDevice;
    NvU32 hMemory;
    void *map;         /* CPU mapping of the vidmem buffer */
    size_t size;
    const char *stage; /* step in progress, for failure reports */
    char err[192];     /* reason for the last failure */
} NVRmFb;

/* Returns 0 on success; on failure f->err says why and nothing stays open. */
int  NVRmFbCreate(NVRmFb *f, size_t size);
void NVRmFbDestroy(NVRmFb *f);

#endif /* _NVIDIA_RM_H_ */
