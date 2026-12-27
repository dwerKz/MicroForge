#!/usr/bin/env bash
# Boots QEMU headless and records boot time, memory use and driver test results.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
REPORT="${REPO_ROOT}/perf-report-$(date -u '+%Y%m%dT%H%M%SZ').md"

T0="$(date +%s%3N)"
LOG_TMP="$(mktemp)"
trap 'rm -f "${LOG_TMP}"' EXIT

python3 - <<'PY' "${REPO_ROOT}/scripts/run_qemu.sh" "${LOG_TMP}" "${T0}" "${REPORT}"
import re, select, subprocess, sys, time, platform

run_sh, log_path, t0_ms, report_path = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
p = subprocess.Popen([run_sh, "--snapshot"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, bufsize=0)
buf = []
ready_ms = None
deadline = time.monotonic() + 120
while time.monotonic() < deadline:
    r, _, _ = select.select([p.stdout], [], [], 0.2)
    if r:
        c = p.stdout.read(4096).decode("utf-8", errors="replace")
        buf.append(c)
        if "[MICROFORGE-READY]" in "".join(buf) and ready_ms is None:
            ready_ms = int(time.time() * 1000) - t0_ms
        if "login:" in "".join(buf):
            break

def wait_for(needle, timeout_s=15.0):
    end = time.monotonic() + timeout_s
    while time.monotonic() < end:
        if needle in "".join(buf):
            return True
        r, _, _ = select.select([p.stdout], [], [], 0.2)
        if r:
            buf.append(p.stdout.read(4096).decode("utf-8", errors="replace"))
    return False

if wait_for("login:", 10.0):
    p.stdin.write(b"root\n"); p.stdin.flush()
    if wait_for("Password:", 15.0):
        p.stdin.write(b"microforge\n"); p.stdin.flush()
        if wait_for("# ", 15.0):
            p.stdin.write(b"cat /proc/meminfo | head -n 5; lsmod; mfhealth --json; /usr/bin/mf_test_drivers; poweroff\n")
            p.stdin.flush()
            out, _ = p.communicate(timeout=60)
        else:
            p.terminate(); out, _ = p.communicate(timeout=5)
    else:
        p.terminate(); out, _ = p.communicate(timeout=5)
else:
    p.terminate(); out, _ = p.communicate(timeout=5)
full = "".join(buf) + out.decode("utf-8", errors="replace")
open(log_path, "w").write(full)

m_up = re.search(r"\[MICROFORGE-READY\] uptime_s=([0-9.]+)", full)
with open(report_path, "w") as rf:
    rf.write("# MicroForge Linux Observed Performance Report\n\n")
    rf.write(f"- Host: `{platform.platform()}`\n")
    rf.write(f"- Wall-clock host->READY: `{ready_ms} ms`\n")
    rf.write(f"- Guest kernel uptime at READY: `{m_up.group(1) if m_up else 'not captured'} s`\n\n")
    rf.write("## Raw Serial Capture (Excerpt)\n\n```text\n")
    rf.write(full[-3500:])
    rf.write("\n```\n")
print(f"Report written to {report_path}")
PY
