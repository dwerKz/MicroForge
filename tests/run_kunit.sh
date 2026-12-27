#!/usr/bin/env bash
# Builds the KUnit helper suites as modules against a configured kernel build tree.
# The suites run when the modules are loaded on a kernel with CONFIG_KUNIT enabled.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
KERNEL_DIR="${1:-}"

if [[ -z "${KERNEL_DIR}" ]]; then
    KERNEL_DIR="$(find "${REPO_ROOT}/output/build" -maxdepth 1 -type d -name 'linux-[0-9]*' 2>/dev/null | head -n1 || true)"
fi

if [[ -z "${KERNEL_DIR}" || ! -f "${KERNEL_DIR}/Module.symvers" ]]; then
    echo "[ERROR] Built kernel tree not found."
    echo "Usage: $0 /path/to/kernel-build   (export ARCH and CROSS_COMPILE when cross building)"
    exit 1
fi

if ! grep -q '^CONFIG_KUNIT=[ym]' "${KERNEL_DIR}/.config"; then
    echo "[ERROR] ${KERNEL_DIR} has no CONFIG_KUNIT (build with ./scripts/build.sh --kunit)"
    exit 1
fi

for drv in virt_temp virt_gpio virt_wdt; do
    make -C "${KERNEL_DIR}" M="${REPO_ROOT}/drivers/${drv}" KUNIT_BUILD=1 modules
done

echo "[kunit] Built. On the target, run: insmod virt_{temp,gpio,wdt}_kunit.ko && dmesg"
