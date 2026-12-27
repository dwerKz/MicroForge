#!/usr/bin/env bash
# Attach gdb-multiarch to a QEMU session launched with ./scripts/run_qemu.sh --debug
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO_ROOT}/configs/versions.env"

VMLINUX="$(find "${REPO_ROOT}/output/build" -maxdepth 2 -name vmlinux -type f 2>/dev/null | head -n1 || true)"
[[ -n "${VMLINUX}" ]] || { echo "[ERROR] vmlinux not found. Build with ./scripts/build.sh --debug"; exit 1; }
command -v gdb-multiarch >/dev/null || { echo "[ERROR] gdb-multiarch missing"; exit 1; }

GDB_INIT="$(mktemp)"
trap 'rm -f "${GDB_INIT}"' EXIT
cat > "${GDB_INIT}" <<EOF
set pagination off
file ${VMLINUX}
target remote localhost:${QEMU_GDB_PORT}
echo \n[MicroForge GDB] Connected. Useful commands:\n
echo   hbreak start_kernel\n
echo   hbreak virt_temp_probe\n
echo   lx-symbols ${REPO_ROOT}/output/build/microforge-drivers-1.0.0\n
echo   continue\n\n
EOF

exec gdb-multiarch -x "${GDB_INIT}"
