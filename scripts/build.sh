#!/usr/bin/env bash
# MicroForge Linux: Buildroot wrapper (drops PATH entries with spaces, common on WSL2)
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BR_SRC="${REPO_ROOT}/buildroot-src"
OUT_DIR="${REPO_ROOT}/output"
DL_DIR="${REPO_ROOT}/dl"
DEFCONFIG="${REPO_ROOT}/configs/microforge_qemu_aarch64_defconfig"

DEBUG_MODE=0
KUNIT_MODE=0
JOBS="$(nproc 2>/dev/null || echo 4)"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --debug) DEBUG_MODE=1; shift ;;
        --kunit) KUNIT_MODE=1; shift ;;
        --jobs|-j) JOBS="$2"; shift 2 ;;
        --help|-h)
            echo "Usage: $0 [--debug] [--kunit] [--jobs N]"
            exit 0
            ;;
        *) echo "Unknown arg: $1"; exit 2 ;;
    esac
done

if [[ ! -d "${BR_SRC}" ]]; then
    echo "[ERROR] Missing ${BR_SRC}. Run ./scripts/fetch_deps.sh first."
    exit 1
fi

CLEAN_PATH="$(printf '%s' "${PATH}" | tr ':' '\n' | awk '!/ / && length($0)>0' | paste -sd: -)"
export PATH="${CLEAN_PATH}"
export BR2_DL_DIR="${DL_DIR}"
mkdir -p "${OUT_DIR}" "${DL_DIR}"

echo "[build] Configuring BR2_EXTERNAL=${REPO_ROOT}/buildroot ..."
make -C "${BR_SRC}" O="${OUT_DIR}" BR2_EXTERNAL="${REPO_ROOT}/buildroot" \
    defconfig BR2_DEFCONFIG="${DEFCONFIG}"

FRAGMENTS="${REPO_ROOT}/kernel/base.fragment"
[[ "${DEBUG_MODE}" -eq 1 ]] && FRAGMENTS="${FRAGMENTS} ${REPO_ROOT}/kernel/debug.fragment"
[[ "${KUNIT_MODE}" -eq 1 ]] && FRAGMENTS="${FRAGMENTS} ${REPO_ROOT}/kernel/kunit.fragment"
if [[ "${DEBUG_MODE}" -eq 1 || "${KUNIT_MODE}" -eq 1 ]]; then
    sed -i "s|^BR2_LINUX_KERNEL_CONFIG_FRAGMENT_FILES=.*|BR2_LINUX_KERNEL_CONFIG_FRAGMENT_FILES=\"${FRAGMENTS}\"|" \
        "${OUT_DIR}/.config"
    make -C "${BR_SRC}" O="${OUT_DIR}" BR2_EXTERNAL="${REPO_ROOT}/buildroot" olddefconfig
fi

START_TS="$(date +%s)"
echo "[build] Building with -j${JOBS}..."
KUNIT_ARGS=()
[[ "${KUNIT_MODE}" -eq 1 ]] && KUNIT_ARGS=(MICROFORGE_KUNIT=1)
make -C "${BR_SRC}" O="${OUT_DIR}" BR2_EXTERNAL="${REPO_ROOT}/buildroot" -j"${JOBS}" "${KUNIT_ARGS[@]}"
END_TS="$(date +%s)"
echo "[build] Completed in $((END_TS - START_TS))s"
echo "[build] Next: ./scripts/build_dtb.sh && ./scripts/run_qemu.sh"
