/*
 * nvidia-drm.h - NVIDIA DRM kernel module for Solaris SPARC
 *
 * This provides a minimal DRM KMS interface that translates DRM ioctls
 * to NVKMS calls, allowing standard tools like modetest to drive the display.
 */

#ifndef _NVIDIA_DRM_H_
#define _NVIDIA_DRM_H_

#include <sys/types.h>
#include <sys/conf.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/file.h>

/* DRM structure definitions - minimal versions needed for ioctl macros */
struct drm_version {
    int version_major;
    int version_minor;
    int version_patchlevel;
    size_t name_len;
    char *name;
    size_t date_len;
    char *date;
    size_t desc_len;
    char *desc;
};

struct drm_get_cap {
    uint64_t capability;
    uint64_t value;
};

struct drm_set_client_cap {
    uint64_t capability;
    uint64_t value;
};

struct drm_mode_card_res {
    uint64_t fb_id_ptr;
    uint64_t crtc_id_ptr;
    uint64_t connector_id_ptr;
    uint64_t encoder_id_ptr;
    uint32_t count_fbs;
    uint32_t count_crtcs;
    uint32_t count_connectors;
    uint32_t count_encoders;
    uint32_t min_width, max_width;
    uint32_t min_height, max_height;
};

struct drm_mode_get_connector {
    uint64_t encoders_ptr;
    uint64_t modes_ptr;
    uint64_t props_ptr;
    uint64_t prop_values_ptr;
    uint32_t count_modes;
    uint32_t count_props;
    uint32_t count_encoders;
    uint32_t encoder_id;
    uint32_t connector_id;
    uint32_t connector_type;
    uint32_t connector_type_id;
    uint32_t connection;
    uint32_t mm_width, mm_height;
    uint32_t subpixel;
    uint32_t pad;
};

/* DRM ioctl command codes - from drm.h */
#define DRM_IOCTL_BASE                  'd'
#define DRM_IO(nr)                      _IO(DRM_IOCTL_BASE, nr)
#define DRM_IOR(nr,type)                _IOR(DRM_IOCTL_BASE, nr, type)
#define DRM_IOW(nr,type)                _IOW(DRM_IOCTL_BASE, nr, type)
#define DRM_IOWR(nr,type)               _IOWR(DRM_IOCTL_BASE, nr, type)

#define DRM_IOCTL_VERSION               DRM_IOWR(0x00, struct drm_version)
#define DRM_IOCTL_GET_UNIQUE            DRM_IOWR(0x01, struct drm_unique)
#define DRM_IOCTL_GET_MAGIC             DRM_IOR(0x02, struct drm_auth)
#define DRM_IOCTL_GET_CAP               DRM_IOWR(0x0c, struct drm_get_cap)
#define DRM_IOCTL_SET_CLIENT_CAP        DRM_IOW(0x0d, struct drm_set_client_cap)

#define DRM_IOCTL_MODE_GETRESOURCES     DRM_IOWR(0xA0, struct drm_mode_card_res)
#define DRM_IOCTL_MODE_GETCRTC          DRM_IOWR(0xA1, struct drm_mode_crtc)
#define DRM_IOCTL_MODE_SETCRTC          DRM_IOWR(0xA2, struct drm_mode_crtc)
#define DRM_IOCTL_MODE_GETENCODER       DRM_IOWR(0xA6, struct drm_mode_get_encoder)
#define DRM_IOCTL_MODE_GETCONNECTOR     DRM_IOWR(0xA7, struct drm_mode_get_connector)
#define DRM_IOCTL_MODE_ADDFB2           DRM_IOWR(0xB8, struct drm_mode_fb_cmd2)
#define DRM_IOCTL_MODE_RMFB             DRM_IOWR(0xAF, unsigned int)
#define DRM_IOCTL_MODE_CREATE_DUMB      DRM_IOWR(0xB2, struct drm_mode_create_dumb)
#define DRM_IOCTL_MODE_MAP_DUMB         DRM_IOWR(0xB3, struct drm_mode_map_dumb)
#define DRM_IOCTL_MODE_DESTROY_DUMB     DRM_IOWR(0xB4, struct drm_mode_destroy_dumb)

/* Driver state structure */
typedef struct nvidia_drm_device {
    dev_info_t *dip;
    int instance;
    kmutex_t lock;

    /* NVKMS handles */
    void *nvkms_fd;         /* File descriptor to nvidia-modeset */
    uint32_t device_handle; /* NVKMS device handle */
    uint32_t disp_handle;   /* NVKMS display handle */

    /* Display info */
    int num_crtcs;
    int num_connectors;
    int num_encoders;
} nvidia_drm_device_t;

/* Function prototypes */
int nvidia_drm_attach(dev_info_t *dip, ddi_attach_cmd_t cmd);
int nvidia_drm_detach(dev_info_t *dip, ddi_detach_cmd_t cmd);
int nvidia_drm_getinfo(dev_info_t *dip, ddi_info_cmd_t cmd, void *arg, void **resultp);
int nvidia_drm_open(dev_t *devp, int flag, int otyp, cred_t *credp);
int nvidia_drm_close(dev_t dev, int flag, int otyp, cred_t *credp);
int nvidia_drm_ioctl(dev_t dev, int cmd, intptr_t arg, int mode, cred_t *credp, int *rvalp);

/* DRM ioctl handlers */
int nvidia_drm_version(nvidia_drm_device_t *nv_dev, intptr_t arg, int mode);
int nvidia_drm_get_cap(nvidia_drm_device_t *nv_dev, intptr_t arg, int mode);
int nvidia_drm_set_client_cap(nvidia_drm_device_t *nv_dev, intptr_t arg, int mode);
int nvidia_drm_mode_getresources(nvidia_drm_device_t *nv_dev, intptr_t arg, int mode);
int nvidia_drm_mode_getconnector(nvidia_drm_device_t *nv_dev, intptr_t arg, int mode);

#endif /* _NVIDIA_DRM_H_ */
