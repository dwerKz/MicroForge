#!/usr/bin/env bash
# Clones pinned Buildroot LTS repository referenced in configs/versions.env
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO_ROOT}/configs/versions.env"

BR_DIR="${REPO_ROOT}/buildroot-src"

if [[ "${1:-}" == "--print-apt" ]]; then
    cat <<'EOF'
sudo apt update && sudo apt install -y \
  build-essential libncurses-dev libssl-dev libelf-dev libfdt-dev zlib1g-dev \
  bc bison flex cpio rsync unzip file perl git wget curl cmake pkg-config \
  python3 python3-pytest python3-yaml qemu-system-arm qemu-utils \
  device-tree-compiler gdb-multiarch clang-format e2fsprogs
EOF
    exit 0
fi

if [[ -d "${BR_DIR}/.git" ]]; then
    echo "[fetch_deps] Buildroot already present at ${BR_DIR}"
    git -C "${BR_DIR}" describe --tags --always
    exit 0
fi

echo "[fetch_deps] Cloning ${BUILDROOT_REPO} @ ${BUILDROOT_REF}..."
git clone --depth 1 --branch "${BUILDROOT_REF}" "${BUILDROOT_REPO}" "${BR_DIR}"
echo "[fetch_deps] Commit: $(git -C "${BR_DIR}" rev-parse HEAD)"
