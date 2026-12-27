#!/usr/bin/env bash
set -euo pipefail

TARGET_DIR="$1"

mkdir -p \
	"${TARGET_DIR}/var/lib/microforge" \
	"${TARGET_DIR}/var/log/microforge" \
	"${TARGET_DIR}/run/microforge/hb" \
	"${TARGET_DIR}/etc/microforge"

# Ensure executable permissions on init scripts
chmod 0755 "${TARGET_DIR}/etc/init.d"/S* 2>/dev/null || true

# Build metadata
BUILD_TS="$(date -u '+%Y-%m-%dT%H:%M:%SZ')"
cat > "${TARGET_DIR}/etc/microforge-release" <<EOF
MICROFORGE_NAME="MicroForge Linux"
MICROFORGE_VERSION="1.0.0"
MICROFORGE_ARCH="aarch64"
MICROFORGE_MACHINE="qemu-virt"
MICROFORGE_BUILD_UTC="${BUILD_TS}"
EOF

echo "[post-build] MicroForge rootfs prepared at ${TARGET_DIR}"
