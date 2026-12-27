# Testing

* **Host checks:** `pytest -v tests/test_userspace_unit.py` checks the repository layout, DT and driver `compatible` strings, init scripts and the UAPI header.
* **KUnit:** build with `./scripts/build.sh --kunit`, or run `./tests/run_kunit.sh /path/to/kernel-build`. Then `insmod` the `*_kunit.ko` modules on the target and read `dmesg`.
* **On target:** `/usr/bin/mf_test_drivers` covers reads, writes, ioctls and their error paths, concurrent access to `/dev/mftemp0`, a GPIO edge event and a watchdog expiry.
* **QEMU:** `MF_RUN_QEMU_TESTS=1 pytest -v tests/test_qemu_system.py` covers boot, `dmesg`, device tree, `mfdiag`, the on-target tests, CLI JSON output, module reload and service recovery.
