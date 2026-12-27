"""Pytest fixtures for QEMU system tests."""
import os
import re
import select
import subprocess
import time
from pathlib import Path
import pytest

REPO = Path(__file__).resolve().parent.parent


class QemuConsole:
    def __init__(self, proc: subprocess.Popen):
        self.proc = proc
        self.pending = ""  # received but not yet consumed by read_until()

    def read_until(self, needle: str | re.Pattern, timeout: float = 90.0) -> str:
        regex = needle if isinstance(needle, re.Pattern) else re.compile(re.escape(needle))
        deadline = time.monotonic() + timeout
        while True:
            match = regex.search(self.pending)
            if match:
                out, self.pending = self.pending[: match.end()], self.pending[match.end() :]
                return out
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Timed out waiting for {regex.pattern!r}. Tail:\n{self.pending[-1500:]}")
            if self.proc.poll() is not None:
                raise RuntimeError(f"QEMU exited early (rc={self.proc.returncode}):\n{self.pending[-2000:]}")
            r, _, _ = select.select([self.proc.stdout], [], [], 0.25)
            if r:
                self.pending += self.proc.stdout.read(4096).decode("utf-8", errors="replace")

    def run(self, cmd: str, timeout: float = 30.0) -> str:
        marker = f"__MF_DONE_{int(time.monotonic() * 1000)}__"
        # The quotes keep the tty echo of this line from matching the marker.
        typed = f'{marker[:5]}""{marker[5:]}'
        self.proc.stdin.write(f"{cmd}; echo {typed}:$?\n".encode("utf-8"))
        self.proc.stdin.flush()
        return self.read_until(re.compile(rf"{marker}:\d+\r?\n"), timeout=timeout)


@pytest.fixture(scope="module")
def qemu_vm():
    if os.environ.get("MF_RUN_QEMU_TESTS") != "1":
        pytest.skip("Set MF_RUN_QEMU_TESTS=1 after building images and DTB")

    run_script = REPO / "scripts/run_qemu.sh"
    proc = subprocess.Popen(
        [str(run_script), "--snapshot"],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        bufsize=0,
    )
    console = QemuConsole(proc)
    try:
        console.read_until("[MICROFORGE-READY]", timeout=120.0)
        console.read_until("login:", timeout=30.0)
        proc.stdin.write(b"root\n")
        proc.stdin.flush()
        console.read_until("Password:", timeout=15.0)
        proc.stdin.write(b"microforge\n")
        proc.stdin.flush()
        console.read_until("#", timeout=15.0)
        yield console
    finally:
        if proc.poll() is None:
            try:
                proc.stdin.write(b"poweroff\n")
                proc.stdin.flush()
                proc.wait(timeout=15)
            except Exception:
                proc.terminate()
                proc.wait(timeout=5)
