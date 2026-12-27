# Limitations

1. Everything targets QEMU `aarch64` `-machine virt` (`cortex-a53`). Nothing has been tried on physical hardware.
2. `virt_temp`, `virt_gpio` and `virt_wdt` are software devices with no MMIO `reg` ranges.
3. `virt_wdt` uses a kernel timer, so it cannot detect a CPU locked up with interrupts disabled.
4. External GPIO transitions are injected through the `pin_stimulus` sysfs file.
5. `mfhwmond` holds GPIO lines 0-2, so other programs get `EBUSY` on them.
6. Manual unbind is disabled for `virt_temp` and `virt_gpio`, because open handles would outlive the device.
7. Versions are pinned in `configs/versions.env` (Buildroot 2025.02, Linux 6.6.83).
8. The full Buildroot CI job only runs on `workflow_dispatch` because it takes a long time.
