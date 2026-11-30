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

int
nvidia_drm_version(nvidia_drm_device_t *nv_dev, intptr_t arg, int mode)
{
    struct drm_version user_ver;
    char name[] = "nvidia-drm";
    char date[] = "20261130";
    char desc[] = "NVIDIA DRM driver for Solaris SPARC";
    uint32_t name_len, date_len, desc_len, copy_len;

    /* Copy in the user's structure to get buffer pointers and lengths */
    if (ddi_copyin((void *)arg, &user_ver, sizeof(user_ver), mode) != 0) {
        return (EFAULT);
    }

    /* Calculate actual lengths (include null terminators) */
    name_len = sizeof(name);
    date_len = sizeof(date);
    desc_len = sizeof(desc);

    /* Copy name string to user buffer if provided */
    if (user_ver.name != NULL && user_ver.name_len > 0) {
        copy_len = (user_ver.name_len < name_len) ?
                   user_ver.name_len : name_len;
        if (ddi_copyout(name, user_ver.name, copy_len, mode) != 0) {
            return (EFAULT);
        }
    }

    /* Copy date string to user buffer if provided */
    if (user_ver.date != NULL && user_ver.date_len > 0) {
        copy_len = (user_ver.date_len < date_len) ?
                   user_ver.date_len : date_len;
        if (ddi_copyout(date, user_ver.date, copy_len, mode) != 0) {
            return (EFAULT);
        }
    }

    /* Copy desc string to user buffer if provided */
    if (user_ver.desc != NULL && user_ver.desc_len > 0) {
        copy_len = (user_ver.desc_len < desc_len) ?
                   user_ver.desc_len : desc_len;
        if (ddi_copyout(desc, user_ver.desc, copy_len, mode) != 0) {
            return (EFAULT);
        }
    }

    /* Update the structure with version info and actual lengths */
    user_ver.version_major = 1;
    user_ver.version_minor = 0;
    user_ver.version_patchlevel = 0;
    user_ver.name_len = name_len - 1;  /* Don't count null terminator */
    user_ver.date_len = date_len - 1;
    user_ver.desc_len = desc_len - 1;

    /* Copy back the updated structure */
    if (ddi_copyout(&user_ver, (void *)arg, sizeof(user_ver), mode) != 0) {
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
