"""Host-side structural and unit sanity checks (no QEMU required)."""
from pathlib import Path
import re

REPO = Path(__file__).resolve().parent.parent


def test_required_directories_exist():
    for d in [
        "buildroot", "board", "kernel", "drivers", "dts",
        "userspace", "services", "tests", "scripts", "configs",
        "docs", ".github/workflows",
    ]:
        assert (REPO / d).is_dir(), f"Missing required directory: {d}"


def test_dt_compatibles_match_drivers():
    dtsi = (REPO / "dts/microforge-virt.dtsi").read_text()
    checks = {
        "microforge,virt-temp": REPO / "drivers/virt_temp/virt_temp.c",
        "microforge,virt-gpio": REPO / "drivers/virt_gpio/virt_gpio.c",
        "microforge,virt-wdt": REPO / "drivers/virt_wdt/virt_wdt.c",
    }
    for compat, driver_file in checks.items():
        assert compat in dtsi, f"{compat} missing from microforge-virt.dtsi"
        assert compat in driver_file.read_text(), f"{compat} missing from {driver_file}"


def test_no_mmio_reg_in_dtsi():
    dtsi = (REPO / "dts/microforge-virt.dtsi").read_text()
    assert re.search(r"^\s*reg\s*=", dtsi, re.MULTILINE) is None, (
        "Virtual DT nodes must not declare MMIO 'reg' ranges"
    )


def test_init_scripts_cover_all_services():
    initd = REPO / "board/microforge/rootfs_overlay/etc/init.d"
    scripts = {p.name for p in initd.iterdir()}
    for expected in [
        "S05storage", "S10modules", "S20network",
        "S30mflogd", "S35mfhwmond", "S40mfhealthd", "S50mfrecoverd", "S99ready",
    ]:
        assert expected in scripts, f"Missing init script: {expected}"


def test_no_system_calls_in_services():
    for cfile in (REPO / "services").rglob("*.c"):
        text = cfile.read_text()
        assert re.search(r"\bsystem\s*\(", text) is None, (
            f"Avoid unsafe system() call in {cfile}"
        )


def test_uapi_header_ioctls_present():
    hdr = (REPO / "drivers/include/uapi/mftemp_uapi.h").read_text()
    for sym in [
        "MFTEMP_IOC_GET_SAMPLE",
        "MFTEMP_IOC_GET_CONFIG",
        "MFTEMP_IOC_SET_CONFIG",
        "MFTEMP_IOC_INJECT_TEMP",
        "MFTEMP_IOC_GET_STATS",
        "MFTEMP_IOC_RESET_STATS",
    ]:
        assert sym in hdr, f"Missing UAPI ioctl: {sym}"


def test_overlay_uses_dtc_native_include():
    ovl = (REPO / "dts/microforge-virt-overlay.dts").read_text()
    assert '/include/ "microforge-virt.dtsi"' in ovl
    assert "#include" not in ovl


def test_driver_core_headers_include_errno():
    for hdr in (REPO / "drivers").rglob("*_core.h"):
        assert "<linux/errno.h>" in hdr.read_text(), f"Missing <linux/errno.h> in {hdr}"


def test_gpio_test_does_not_collide_with_mfhwmond():
    hwm = (REPO / "services/mfhwmond/mfhwmond.c").read_text()
    tst = (REPO / "tests/test_drivers_c.c").read_text()
    assert "lines < 3" in hwm
    assert "in_req.offsets[0] = 3;" in tst


def test_no_usleep_in_userspace_or_services():
    for d in ("userspace", "services"):
        for cfile in (REPO / d).rglob("*.c"):
            assert "usleep(" not in cfile.read_text(), f"Replace usleep() with nanosleep() in {cfile}"
