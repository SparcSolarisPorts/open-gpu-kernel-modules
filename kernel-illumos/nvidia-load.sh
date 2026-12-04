#!/bin/bash
#
# NVIDIA GPU driver manual load script
#
# This script loads the NVIDIA kernel modules and attaches the GPU,
# then starts GDM with keyboard and mouse support.
#
# Run this after each boot: sudo ./nvidia-load.sh
#

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

echo "Loading NVIDIA driver..."

# Load modules without binding to GPU
"$SCRIPT_DIR/nvtest.sh" load -n -m

# Bind to GPU device
"$SCRIPT_DIR/nvtest.sh" bind

# Keep the configuration (cancel watchdog)
"$SCRIPT_DIR/nvtest.sh" keep

echo "NVIDIA driver loaded successfully"

# Check if GPU is attached
if ! prtconf -D | grep -q "driver name: nvidia"; then
    echo "ERROR: GPU did not attach properly"
    exit 1
fi

echo "Starting GDM..."
svcadm enable gdm

echo "Done! GDM should start shortly."
