#!/bin/bash
#
# NVIDIA GPU driver startup service method script
#
# This script installs the NVIDIA kernel modules from /opt/nvidia/
# and loads them using nvtest.sh for controlled, serial initialization.
#

. /lib/svc/share/smf_include.sh

NVTEST_PATH="/export/home/solaris/git/open-gpu-kernel-modules/kernel-illumos/nvtest.sh"
NVIDIA_MODULES_SRC="/opt/nvidia/modules"
NVIDIA_CONF_SRC="/opt/nvidia/conf"

case "$1" in
start)
    if [ ! -x "$NVTEST_PATH" ]; then
        echo "ERROR: nvtest.sh not found at $NVTEST_PATH"
        exit $SMF_EXIT_ERR_CONFIG
    fi

    # Check if modules are staged
    if [ ! -f "$NVIDIA_MODULES_SRC/nvidia" ] || [ ! -f "$NVIDIA_MODULES_SRC/nvidia_modeset" ]; then
        echo "ERROR: NVIDIA kernel modules not found in $NVIDIA_MODULES_SRC"
        exit $SMF_EXIT_ERR_CONFIG
    fi

    # Check if already loaded
    if modinfo | grep -q "NVIDIA GPU driver"; then
        echo "NVIDIA driver already loaded, attaching GPU..."
    else
        # Install modules to /kernel/drv/
        echo "Installing NVIDIA kernel modules..."
        mkdir -p /kernel/drv/sparcv9
        cp "$NVIDIA_MODULES_SRC/nvidia" /kernel/drv/sparcv9/nvidia
        cp "$NVIDIA_MODULES_SRC/nvidia_modeset" /kernel/drv/sparcv9/nvidia_modeset
        chmod 755 /kernel/drv/sparcv9/nvidia /kernel/drv/sparcv9/nvidia_modeset

        # Install .conf files
        cp "$NVIDIA_CONF_SRC/nvidia.conf" /kernel/drv/nvidia.conf
        cp "$NVIDIA_CONF_SRC/nvidia_modeset.conf" /kernel/drv/nvidia_modeset.conf
        chmod 644 /kernel/drv/nvidia.conf /kernel/drv/nvidia_modeset.conf

        # Load modules without binding to GPU
        echo "Loading NVIDIA kernel modules..."
        $NVTEST_PATH load -n
        if [ $? -ne 0 ]; then
            echo "ERROR: Failed to load NVIDIA modules"
            exit $SMF_EXIT_ERR_FATAL
        fi
    fi

    # Bind to GPU device (whether freshly loaded or already loaded)
    echo "Attaching NVIDIA GPU..."
    $NVTEST_PATH bind
    if [ $? -ne 0 ]; then
        echo "ERROR: Failed to bind NVIDIA GPU"
        exit $SMF_EXIT_ERR_FATAL
    fi

    # Keep the configuration (cancel watchdog)
    echo "NVIDIA driver loaded successfully"
    $NVTEST_PATH keep
    exit $SMF_EXIT_OK
    ;;

stop)
    # Revert driver (unload modules)
    echo "Unloading NVIDIA kernel modules..."
    if [ -x "$NVTEST_PATH" ]; then
        $NVTEST_PATH revert
    fi

    # Remove kernel modules
    rm -f /kernel/drv/sparcv9/nvidia
    rm -f /kernel/drv/sparcv9/nvidia_modeset
    rm -f /kernel/drv/nvidia.conf
    rm -f /kernel/drv/nvidia_modeset.conf

    exit $SMF_EXIT_OK
    ;;

*)
    echo "Usage: $0 {start|stop}"
    exit $SMF_EXIT_ERR_FATAL
    ;;
esac
