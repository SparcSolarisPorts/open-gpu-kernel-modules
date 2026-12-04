#!/bin/bash
#
# NVIDIA GPU driver startup service method script
#
# This script loads the NVIDIA kernel modules and attaches the GPU
# using nvtest.sh to ensure controlled, serial initialization.
#

. /lib/svc/share/smf_include.sh

NVTEST_PATH="/export/home/solaris/git/open-gpu-kernel-modules/kernel-illumos/nvtest.sh"

case "$1" in
start)
    if [ ! -x "$NVTEST_PATH" ]; then
        echo "ERROR: nvtest.sh not found at $NVTEST_PATH"
        exit $SMF_EXIT_ERR_CONFIG
    fi

    # Load modules without binding to GPU
    echo "Loading NVIDIA kernel modules..."
    $NVTEST_PATH load -n
    if [ $? -ne 0 ]; then
        echo "ERROR: Failed to load NVIDIA modules"
        exit $SMF_EXIT_ERR_FATAL
    fi

    # Bind to GPU device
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
    exit $SMF_EXIT_OK
    ;;

*)
    echo "Usage: $0 {start|stop}"
    exit $SMF_EXIT_ERR_FATAL
    ;;
esac
