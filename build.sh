#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds VOXBORG with fm1-base's build.py.
# Usage: ./build.sh [--no-ble] [--release X.Y.Z] [--host | --web | --rfm1]
set -e
cd "$(dirname "$0")"
# RemoteFM1's microphone ("ain1") is a small addition to fm1-base, applied once
if ! grep -q rfm1_audio_in base/host/rfm1.c; then
    git -C base apply ../patches/fm1-base-voxborg.patch
fi
exec "${PYTHON:-python3}" base/tools/build.py app "$@"
