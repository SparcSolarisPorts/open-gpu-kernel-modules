#!/bin/bash
#
# NVIDIA GPU driver startup service method script
#
# This script installs the NVIDIA kernel modules from /opt/nvidia/
# and binds them to the GPU using update_drv.
#

. /lib/svc/share/smf_include.sh

NVIDIA_MODULES_SRC="/opt/nvidia/modules"
NVIDIA_CONF_SRC="/opt/nvidia/conf"
D=/export/home/solaris/git/open-gpu-kernel-modules/kernel-illumos/_out/SunOS_sparcv9

case "$1" in
start)
    # Check if modules are staged
    if [ ! -f "$NVIDIA_MODULES_SRC/nvidia" ] || [ ! -f "$NVIDIA_MODULES_SRC/nvidia_modeset" ]; then
        echo "ERROR: NVIDIA kernel modules not found in $NVIDIA_MODULES_SRC"
        exit $SMF_EXIT_ERR_CONFIG
    fi

    # Install modules to /kernel/drv/ if not already there
    if [ ! -f /kernel/drv/sparcv9/nvidia ]; then
        echo "Installing NVIDIA kernel modules..."
        mkdir -p /kernel/drv/sparcv9
        cp "$NVIDIA_MODULES_SRC/nvidia" /kernel/drv/sparcv9/nvidia
        cp "$NVIDIA_MODULES_SRC/nvidia_modeset" /kernel/drv/sparcv9/nvidia_modeset
        chmod 755 /kernel/drv/sparcv9/nvidia /kernel/drv/sparcv9/nvidia_modeset

        # Install .conf files
        cp "$NVIDIA_CONF_SRC/nvidia.conf" /kernel/drv/nvidia.conf
        cp "$NVIDIA_CONF_SRC/nvidia_modeset.conf" /kernel/drv/nvidia_modeset.conf
        chmod 644 /kernel/drv/nvidia.conf /kernel/drv/nvidia_modeset.conf
    fi

    # Add PCI aliases to bind driver to GPU
    echo "Binding NVIDIA driver to GPU..."
    update_drv -a -i "$(tr '\n' ' ' < $D/nvidia.aliases)" nvidia
    if [ $? -ne 0 ]; then
        echo "ERROR: Failed to bind NVIDIA driver"
        exit $SMF_EXIT_ERR_FATAL
    fi

    echo "NVIDIA driver loaded successfully"
    exit $SMF_EXIT_OK
    ;;

stop)
    # Remove PCI aliases
    echo "Unbinding NVIDIA driver from GPU..."
    if [ -f "$D/nvidia.aliases" ]; then
        for alias in $(cat $D/nvidia.aliases); do
            update_drv -d -i "$alias" nvidia 2>/dev/null
        done
    fi

    # Unload modules
    modunload -i $(modinfo | grep "NVIDIA GPU driver" | awk '{print $1}') 2>/dev/null
    modunload -i $(modinfo | grep "NVIDIA modeset" | awk '{print $1}') 2>/dev/null

    exit $SMF_EXIT_OK
    ;;

*)
    echo "Usage: $0 {start|stop}"
    exit $SMF_EXIT_ERR_FATAL
    ;;
esac
