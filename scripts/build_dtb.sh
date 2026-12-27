#!/usr/bin/env bash
# Dumps QEMU virt base DTB using exact runtime flags and applies MicroForge overlay.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO_ROOT}/configs/versions.env"

OUT_DIR="${REPO_ROOT}/output/images"
mkdir -p "${OUT_DIR}"
BASE_DTB="${OUT_DIR}/base-virt.dtb"
OVL_DTBO="${OUT_DIR}/microforge-virt.dtbo"
FINAL_DTB="${OUT_DIR}/microforge-virt.dtb"

QEMU_BIN="qemu-system-${QEMU_ARCH}"
command -v "${QEMU_BIN}" >/dev/null || { echo "[ERROR] ${QEMU_BIN} missing"; exit 1; }
command -v dtc >/dev/null || { echo "[ERROR] dtc missing"; exit 1; }
command -v fdtoverlay >/dev/null || { echo "[ERROR] fdtoverlay missing"; exit 1; }

echo "[build_dtb] Dumping base DTB for -machine ${QEMU_MACHINE} -cpu ${QEMU_CPU} -m ${QEMU_MEM_MB} -smp ${QEMU_SMP}"
"${QEMU_BIN}" \
    -machine "${QEMU_MACHINE},dumpdtb=${BASE_DTB}" \
    -cpu "${QEMU_CPU}" \
    -m "${QEMU_MEM_MB}" \
    -smp "${QEMU_SMP}" \
    -nographic >/dev/null 2>&1 || true

[[ -s "${BASE_DTB}" ]] || { echo "[ERROR] Failed to dump ${BASE_DTB}"; exit 1; }

echo "[build_dtb] Compiling overlay microforge-virt-overlay.dts ..."
dtc -@ -I dts -O dtb -i "${REPO_ROOT}/dts" \
    -o "${OVL_DTBO}" "${REPO_ROOT}/dts/microforge-virt-overlay.dts"

echo "[build_dtb] Applying overlay via fdtoverlay ..."
fdtoverlay -i "${BASE_DTB}" -o "${FINAL_DTB}" "${OVL_DTBO}"
echo "[build_dtb] Generated ${FINAL_DTB} ($(stat -c%s "${FINAL_DTB}") bytes)"
