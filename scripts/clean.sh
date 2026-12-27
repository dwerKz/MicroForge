#!/usr/bin/env bash
set -euo pipefail
REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

case "${1:---soft}" in
    --soft)
        rm -rf "${REPO_ROOT}/output/images"/*.dtb "${REPO_ROOT}/output/images"/*.dtbo
        echo "[clean] Removed generated DTBs."
        ;;
    --data)
        rm -f "${REPO_ROOT}/output/data.ext4"
        echo "[clean] Removed persistent data.ext4."
        ;;
    --all)
        rm -rf "${REPO_ROOT}/output"
        echo "[clean] Removed output/ (kept dl/ and buildroot-src/)."
        ;;
    *)
        echo "Usage: $0 [--soft|--data|--all]"
        exit 2
        ;;
esac
