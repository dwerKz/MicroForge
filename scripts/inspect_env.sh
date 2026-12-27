#!/usr/bin/env bash
# MicroForge Linux: environment check (read-only)
set -u

echo "=== MicroForge Linux Environment Inspection ==="
echo "Timestamp (UTC): $(date -u '+%Y-%m-%dT%H:%M:%SZ')"
uname -srmo
[[ -f /etc/os-release ]] && grep -E '^(PRETTY_NAME|VERSION_ID)=' /etc/os-release || true
grep -qiE 'microsoft|wsl' /proc/version 2>/dev/null && echo "WSL detected: yes" || echo "WSL detected: no"
echo "Working directory: $(pwd)"
case "$(pwd)" in
    /mnt/[a-z]/*|/mnt/[a-z]) echo "[WARN] On /mnt/*. Move repo to native ext4 WSL2 FS (e.g. ~/microforge-linux)." ;;
    *) echo "[OK] Native Linux filesystem." ;;
esac
echo "CPU cores: $(nproc 2>/dev/null || echo unknown)"
command -v free >/dev/null 2>&1 && free -h | sed -n '1,2p'
df -h .
for cmd in gcc g++ make patch cpio rsync unzip bc flex bison file perl tar gzip bzip2 xz wget curl git cmake pkg-config python3 qemu-system-aarch64 qemu-img dtc fdtoverlay gdb-multiarch clang-format docker; do
    if command -v "$cmd" >/dev/null 2>&1; then
        printf "[OK]      %s\n" "$cmd"
    else
        printf "[MISSING] %s\n" "$cmd"
    fi
done
[[ "$PATH" == *" "* ]] && echo "[WARN] PATH contains spaces (sanitized automatically by scripts/build.sh)." || echo "[OK] PATH has no spaces."
echo "=== Done ==="
