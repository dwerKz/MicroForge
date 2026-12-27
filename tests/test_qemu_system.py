"""End-to-end QEMU system validation suite for MicroForge Linux."""
import json
import re
import time


def _extract_rc(output: str) -> int:
    m = re.search(r"__MF_DONE_\d+__:(\d+)", output)
    assert m, f"Missing completion marker in output:\n{output}"
    return int(m.group(1))


def test_boot_dmesg_clean(qemu_vm):
    out = qemu_vm.run("dmesg | grep -iE 'kernel panic|oops|call trace|segfault|BUG:' || true")
    assert _extract_rc(out) == 0
    lines = [l for l in out.splitlines() if "grep" not in l and "__MF_DONE_" not in l]
    assert not any(k in "\n".join(lines).lower() for k in ["kernel panic", "oops", "call trace", "bug:"])


def test_device_tree_nodes_present(qemu_vm):
    out = qemu_vm.run("ls /proc/device-tree/microforge-bus")
    assert _extract_rc(out) == 0
    for node in ["virtual-temp-sensor", "virtual-gpio", "virtual-watchdog"]:
        assert node in out


def test_mfdiag_passes(qemu_vm):
    out = qemu_vm.run("mfdiag --json")
    assert _extract_rc(out) == 0
    m = re.search(r"(\{.*\})", out, re.DOTALL)
    assert m, f"No JSON in mfdiag output:\n{out}"
    data = json.loads(m.group(1))
    assert data["ok"] is True
    assert data["failed"] == 0


def test_on_target_c_driver_tests(qemu_vm):
    out = qemu_vm.run("/usr/bin/mf_test_drivers", timeout=45.0)
    assert _extract_rc(out) == 0
    assert "0 failed" in out


def test_userspace_clis_json(qemu_vm):
    for cmd in [
        "mfsensor --get --hwmon-check --json",
        "mfgpio --info --json",
        "mfhealth --json",
    ]:
        out = qemu_vm.run(cmd)
        assert _extract_rc(out) == 0
        m = re.search(r"(\{.*\})", out)
        assert m, f"Expected JSON from {cmd}:\n{out}"
        json.loads(m.group(1))


def test_module_unload_reload_clean(qemu_vm):
    out = qemu_vm.run(
        "/etc/init.d/S50mfrecoverd stop && /etc/init.d/S35mfhwmond stop && "
        "rmmod virt_wdt virt_gpio virt_temp && "
        "modprobe virt_temp && modprobe virt_gpio && modprobe virt_wdt && "
        "/etc/init.d/S35mfhwmond start && /etc/init.d/S50mfrecoverd start"
    )
    assert _extract_rc(out) == 0


def _extract_pid(output: str) -> str | None:
    lines = [l.strip() for l in output.splitlines() if "cat " not in l and "__MF_DONE_" not in l]
    m = re.search(r"^(\d+)$", "\n".join(lines), re.MULTILINE)
    return m.group(1) if m else None


def test_service_recovery_on_kill(qemu_vm):
    pid_out = qemu_vm.run("cat /run/microforge/mfhwmond.pid")
    old_pid = _extract_pid(pid_out)
    assert old_pid is not None, f"Could not parse old PID from:\n{pid_out}"
    qemu_vm.run(f"kill -9 {old_pid}")
    new_pid = None
    deadline = time.monotonic() + 15.0
    while time.monotonic() < deadline:
        new_out = qemu_vm.run("cat /run/microforge/mfhwmond.pid || true")
        cand = _extract_pid(new_out)
        if cand and cand != old_pid:
            new_pid = cand
            break
        time.sleep(1.0)
    assert new_pid is not None, f"mfhwmond was not restarted (old_pid={old_pid})"
    # The supervisor logs only after the init script returns, so poll for it.
    deadline = time.monotonic() + 10.0
    while True:
        log_out = qemu_vm.run("mflog --service mfrecoverd --tail 20")
        if "SERVICE_RESTARTED" in log_out or time.monotonic() >= deadline:
            break
        time.sleep(0.5)
    assert "SERVICE_RESTARTED" in log_out, log_out
    # Only the killed service may be reported; restarting it must not take down the others.
    time.sleep(5.0)
    log_out = qemu_vm.run("mflog --service mfrecoverd --tail 20")
    for healthy in ("mflogd", "mfhealthd"):
        assert f"service={healthy}" not in log_out, log_out
