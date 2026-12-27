#!/usr/bin/env bash
set -euo pipefail

BINARIES_DIR="$1"
echo "[post-image] Images available in ${BINARIES_DIR}:"
ls -lh "${BINARIES_DIR}"/Image "${BINARIES_DIR}"/rootfs.ext4 2>/dev/null || true
echo "[post-image] Run scripts/build_dtb.sh to generate microforge-virt.dtb matching runtime QEMU flags."
