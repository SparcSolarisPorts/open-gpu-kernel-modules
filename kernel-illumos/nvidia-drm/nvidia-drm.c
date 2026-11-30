/*
 * nvidia-drm.c - NVIDIA DRM kernel module for Solaris SPARC
 *
 * Provides a minimal DRM KMS interface over NVKMS.
 */

#include <sys/types.h>
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/file.h>
#include <sys/open.h>
#include <sys/cred.h>
#include <sys/conf.h>
#include <sys/stat.h>
#include <sys/modctl.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/ksynch.h>

#include "nvidia-drm.h"

static void *nvidia_drm_state;

static struct cb_ops nvidia_drm_cb_ops = {
    nvidia_drm_open,        /* open */
    nvidia_drm_close,       /* close */
    nodev,                  /* strategy */
    nodev,                  /* print */
    nodev,                  /* dump */
    nodev,                  /* read */
    nodev,                  /* write */
    nvidia_drm_ioctl,       /* ioctl */
    nodev,                  /* devmap */
    nodev,                  /* mmap */
    nodev,                  /* segmap */
    nochpoll,               /* poll */
    ddi_prop_op,            /* prop_op */
    NULL,                   /* streamtab */
    D_NEW | D_MP | D_64BIT, /* flags */
    CB_REV,                 /* rev */
    nodev,                  /* aread */
    nodev                   /* awrite */
};

static struct dev_ops nvidia_drm_dev_ops = {
    DEVO_REV,               /* devo_rev */
    0,                      /* refcnt */
    nvidia_drm_getinfo,     /* getinfo */
    nulldev,                /* identify */
    nulldev,                /* probe */
    nvidia_drm_attach,      /* attach */
    nvidia_drm_detach,      /* detach */
    nodev,                  /* reset */
    &nvidia_drm_cb_ops,     /* cb_ops */
    NULL,                   /* bus_ops */
    NULL,                   /* power */
    ddi_quiesce_not_needed  /* quiesce */
};

static struct modldrv nvidia_drm_modldrv = {
    &mod_driverops,
    "NVIDIA DRM driver",
    &nvidia_drm_dev_ops
};

static struct modlinkage nvidia_drm_modlinkage = {
    MODREV_1,
    &nvidia_drm_modldrv,
    NULL
};

/*
 * Module load/unload entry points
 */
int
_init(void)
{
    int error;

    if ((error = ddi_soft_state_init(&nvidia_drm_state,
        sizeof(nvidia_drm_device_t), 1)) != 0) {
        return (error);
    }

    if ((error = mod_install(&nvidia_drm_modlinkage)) != 0) {
        ddi_soft_state_fini(&nvidia_drm_state);
        return (error);
    }

    return (0);
}

int
_fini(void)
{
    int error;

    if ((error = mod_remove(&nvidia_drm_modlinkage)) != 0) {
        return (error);
    }

    ddi_soft_state_fini(&nvidia_drm_state);
    return (0);
}

int
_info(struct modinfo *modinfop)
{
    return (mod_info(&nvidia_drm_modlinkage, modinfop));
}

/*
 * Device operations
 */
int
nvidia_drm_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
    nvidia_drm_device_t *nv_dev;
    int instance;

    if (cmd != DDI_ATTACH) {
        return (DDI_FAILURE);
    }

    instance = ddi_get_instance(dip);

    if (ddi_soft_state_zalloc(nvidia_drm_state, instance) != DDI_SUCCESS) {
        return (DDI_FAILURE);
    }

    nv_dev = ddi_get_soft_state(nvidia_drm_state, instance);
    if (nv_dev == NULL) {
        ddi_soft_state_free(nvidia_drm_state, instance);
        return (DDI_FAILURE);
    }

    nv_dev->dip = dip;
    nv_dev->instance = instance;
    mutex_init(&nv_dev->lock, NULL, MUTEX_DRIVER, NULL);

    /* Create device node /dev/nvidia-drm0 */
    if (ddi_create_minor_node(dip, "nvidia-drm", S_IFCHR,
        instance, DDI_PSEUDO, 0) != DDI_SUCCESS) {
        mutex_destroy(&nv_dev->lock);
        ddi_soft_state_free(nvidia_drm_state, instance);
        return (DDI_FAILURE);
    }

    ddi_report_dev(dip);
    cmn_err(CE_CONT, "?nvidia-drm%d: attached\n", instance);

    return (DDI_SUCCESS);
}

int
nvidia_drm_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
    nvidia_drm_device_t *nv_dev;
    int instance;

    if (cmd != DDI_DETACH) {
        return (DDI_FAILURE);
    }

    instance = ddi_get_instance(dip);
    nv_dev = ddi_get_soft_state(nvidia_drm_state, instance);
    if (nv_dev == NULL) {
        return (DDI_FAILURE);
    }

    ddi_remove_minor_node(dip, NULL);
    mutex_destroy(&nv_dev->lock);
    ddi_soft_state_free(nvidia_drm_state, instance);

    cmn_err(CE_CONT, "?nvidia-drm%d: detached\n", instance);
    return (DDI_SUCCESS);
}

int
nvidia_drm_getinfo(dev_info_t *dip, ddi_info_cmd_t cmd, void *arg, void **resultp)
{
    nvidia_drm_device_t *nv_dev;
    int instance;
    int error = DDI_SUCCESS;

    instance = getminor((dev_t)arg);

    switch (cmd) {
    case DDI_INFO_DEVT2DEVINFO:
        nv_dev = ddi_get_soft_state(nvidia_drm_state, instance);
        if (nv_dev == NULL) {
            *resultp = NULL;
            error = DDI_FAILURE;
        } else {
            *resultp = nv_dev->dip;
        }
        break;

    case DDI_INFO_DEVT2INSTANCE:
        *resultp = (void *)(uintptr_t)instance;
        break;

    default:
        error = DDI_FAILURE;
        break;
    }

    return (error);
}

int
nvidia_drm_open(dev_t *devp, int flag, int otyp, cred_t *credp)
{
    nvidia_drm_device_t *nv_dev;
    int instance;

    if (otyp != OTYP_CHR) {
        return (EINVAL);
    }

    instance = getminor(*devp);
    nv_dev = ddi_get_soft_state(nvidia_drm_state, instance);
    if (nv_dev == NULL) {
        return (ENXIO);
    }

    return (0);
}

int
nvidia_drm_close(dev_t dev, int flag, int otyp, cred_t *credp)
{
    return (0);
}

int
nvidia_drm_ioctl(dev_t dev, int cmd, intptr_t arg, int mode,
    cred_t *credp, int *rvalp)
{
    nvidia_drm_device_t *nv_dev;
    int instance;
    int error = 0;

    instance = getminor(dev);
    nv_dev = ddi_get_soft_state(nvidia_drm_state, instance);
    if (nv_dev == NULL) {
        return (ENXIO);
    }

    switch (cmd) {
    case DRM_IOCTL_VERSION:
        error = nvidia_drm_version(nv_dev, arg, mode);
        break;

    case DRM_IOCTL_GET_CAP:
        error = nvidia_drm_get_cap(nv_dev, arg, mode);
        break;

    case DRM_IOCTL_SET_CLIENT_CAP:
        error = nvidia_drm_set_client_cap(nv_dev, arg, mode);
        break;

    case DRM_IOCTL_MODE_GETRESOURCES:
        error = nvidia_drm_mode_getresources(nv_dev, arg, mode);
        break;

    case DRM_IOCTL_MODE_GETCONNECTOR:
        error = nvidia_drm_mode_getconnector(nv_dev, arg, mode);
        break;

    default:
        cmn_err(CE_NOTE, "nvidia-drm: unknown ioctl 0x%x", cmd);
        error = ENOTTY;
        break;
    }

    return (error);
}

/*
 * DRM ioctl implementations
 */

/* DRM structure definitions - minimal versions from drm.h */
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

int
nvidia_drm_version(nvidia_drm_device_t *nv_dev, intptr_t arg, int mode)
{
    struct drm_version ver;
    char name[] = "nvidia-drm";
    char date[] = "20261130";
    char desc[] = "NVIDIA DRM driver for Solaris SPARC";

    if (ddi_copyin((void *)arg, &ver, sizeof(ver), mode) != 0) {
        return (EFAULT);
    }

    ver.version_major = 1;
    ver.version_minor = 0;
    ver.version_patchlevel = 0;

    /* Copy name if buffer provided */
    if (ver.name != NULL && ver.name_len > 0) {
        size_t len = min(ver.name_len, sizeof(name));
        if (ddi_copyout(name, ver.name, len, mode) != 0) {
            return (EFAULT);
        }
    }
    ver.name_len = sizeof(name) - 1;

    /* Copy date if buffer provided */
    if (ver.date != NULL && ver.date_len > 0) {
        size_t len = min(ver.date_len, sizeof(date));
        if (ddi_copyout(date, ver.date, len, mode) != 0) {
            return (EFAULT);
        }
    }
    ver.date_len = sizeof(date) - 1;

    /* Copy desc if buffer provided */
    if (ver.desc != NULL && ver.desc_len > 0) {
        size_t len = min(ver.desc_len, sizeof(desc));
        if (ddi_copyout(desc, ver.desc, len, mode) != 0) {
            return (EFAULT);
        }
    }
    ver.desc_len = sizeof(desc) - 1;

    if (ddi_copyout(&ver, (void *)arg, sizeof(ver), mode) != 0) {
        return (EFAULT);
    }

    return (0);
}

/* Stub implementations for other ioctls */
int
nvidia_drm_get_cap(nvidia_drm_device_t *nv_dev, intptr_t arg, int mode)
{
    /* TODO: Implement capability queries */
    return (ENOTSUP);
}

int
nvidia_drm_set_client_cap(nvidia_drm_device_t *nv_dev, intptr_t arg, int mode)
{
    /* TODO: Implement client capability setting */
    return (0);  /* Pretend success for now */
}

int
nvidia_drm_mode_getresources(nvidia_drm_device_t *nv_dev, intptr_t arg, int mode)
{
    /* TODO: Query NVKMS and return display resources */
    return (ENOTSUP);
}

int
nvidia_drm_mode_getconnector(nvidia_drm_device_t *nv_dev, intptr_t arg, int mode)
{
    /* TODO: Query NVKMS and return connector info */
    return (ENOTSUP);
}
