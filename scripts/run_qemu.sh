#!/usr/bin/env bash
# Launch MicroForge Linux in QEMU aarch64 virt
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO_ROOT}/configs/versions.env"

IMAGES_DIR="${REPO_ROOT}/output/images"
KERNEL="${IMAGES_DIR}/Image"
ROOTFS="${IMAGES_DIR}/rootfs.ext4"
DTB="${IMAGES_DIR}/microforge-virt.dtb"
DATA_DISK="${REPO_ROOT}/output/data.ext4"

DEBUG=0
SNAPSHOT=0
RW_ROOT=0
APPEND_EXTRA=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --debug) DEBUG=1; APPEND_EXTRA="nokaslr"; shift ;;
        --snapshot) SNAPSHOT=1; shift ;;
        --rw) RW_ROOT=1; shift ;;
        --help|-h)
            echo "Usage: $0 [--debug] [--snapshot] [--rw]"
            exit 0
            ;;
        *) echo "Unknown arg: $1"; exit 2 ;;
    esac
done

[[ -f "${KERNEL}" && -f "${ROOTFS}" ]] || { echo "[ERROR] Build images first (./scripts/build.sh)"; exit 1; }
[[ -f "${DTB}" ]] || "${REPO_ROOT}/scripts/build_dtb.sh"

if [[ ! -f "${DATA_DISK}" ]]; then
    echo "[run_qemu] Creating 64M persistent data disk at ${DATA_DISK}..."
    dd if=/dev/zero of="${DATA_DISK}" bs=1M count=64 status=none
    mkfs.ext4 -q -L mfdata "${DATA_DISK}"
fi

ROOT_OPT="ro"
[[ "${RW_ROOT}" -eq 1 ]] && ROOT_OPT="rw"

QEMU_ARGS=(
    -machine "${QEMU_MACHINE}"
    -cpu "${QEMU_CPU}"
    -m "${QEMU_MEM_MB}"
    -smp "${QEMU_SMP}"
    -kernel "${KERNEL}"
    -dtb "${DTB}"
    -append "console=ttyAMA0,115200 root=/dev/vda rootwait ${ROOT_OPT} init=/sbin/init ${APPEND_EXTRA}"
    # virtio-mmio: the last disk on the command line is /dev/vda, so rootfs goes last
    -drive "file=${DATA_DISK},if=none,format=raw,id=hd1"
    -device "virtio-blk-device,drive=hd1"
    -drive "file=${ROOTFS},if=none,format=raw,id=hd0"
    -device "virtio-blk-device,drive=hd0"
    -netdev "user,id=net0,hostfwd=tcp:127.0.0.1:${QEMU_SSH_FWD_PORT}-:22"
    -device "virtio-net-device,netdev=net0"
    -nographic
)

[[ "${SNAPSHOT}" -eq 1 ]] && QEMU_ARGS+=(-snapshot)
if [[ "${DEBUG}" -eq 1 ]]; then
    echo "[run_qemu] Waiting for GDB on tcp::${QEMU_GDB_PORT} (run ./scripts/debug_qemu.sh in another terminal)"
    QEMU_ARGS+=(-gdb "tcp::${QEMU_GDB_PORT}" -S)
fi

exec "qemu-system-${QEMU_ARCH}" "${QEMU_ARGS[@]}"
