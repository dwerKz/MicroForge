# MicroForge Linux

An educational embedded Linux distribution for QEMU `virt` (`aarch64`), built with Buildroot. It contains three platform drivers (`virt_temp`, `virt_gpio`, `virt_wdt`), a Device Tree overlay, C command line tools, supervised system services, tests and a CI workflow.

## Status

The kernel (6.6.83), drivers, userspace, init scripts and tests run in QEMU with a minimal BusyBox root filesystem. The full Buildroot image and the Docker build have not been tested yet, and nothing has been tried on physical hardware.

## Screenshots

Rendered from serial console output captured in QEMU (test kernel with a BusyBox root filesystem, not the Buildroot image).

| | |
|---|---|
| ![Boot](docs/screenshots/01-boot.png) | ![Diagnostics](docs/screenshots/02-mfdiag.png) |
| ![Tools](docs/screenshots/03-tools.png) | ![Service recovery](docs/screenshots/04-recovery.png) |

![Driver tests](docs/screenshots/05-driver-tests.png)

## Quick Start (WSL2 Ubuntu 22.04 / 24.04)

Clone/extract on the **native WSL2 ext4 filesystem** (e.g. `~/microforge-linux`), never under `/mnt/c/`.

```bash
chmod +x scripts/*.sh board/microforge/*.sh board/microforge/rootfs_overlay/etc/init.d/S* tests/*.sh
./scripts/inspect_env.sh
./scripts/fetch_deps.sh              # clones the pinned Buildroot tag
./scripts/build.sh                   # builds kernel Image, rootfs.ext4, modules, CLIs, daemons
./scripts/build_dtb.sh               # dumps QEMU virt base DTB + applies MicroForge overlay
./scripts/run_qemu.sh                # boots QEMU with persistent data.ext4 & SLIRP network
```

Inside QEMU:
```sh
mfdiag                               # full hardware/DT/driver/service health check
mfsensor --get --hwmon-check --json  # read /dev/mftemp0 & cross-check hwmon
mfgpio --info --json                 # inspect /dev/gpiochipN (microforge-virt-gpio)
mfhealth --json                      # CPU, memory, and daemon heartbeat status
mflog --tail 20                      # inspect persistent NDJSON event log
```

## Licensing

* Kernel modules & KUnit tests (`drivers/`): **GPL-2.0-only**
* Device Tree files (`dts/`): **GPL-2.0-only OR BSD-2-Clause**
* Userspace libraries, CLIs, services, tests, scripts, docs: **MIT** (see `LICENSE`)

Full license texts are in `LICENSES/`.

## Repository Layout

* `buildroot/`: `BR2_EXTERNAL` tree (`MICROFORGE`)
* `board/microforge/`: rootfs overlay, BusyBox `inittab`, `Sxx` init scripts, post-build/post-image hooks
* `kernel/`: Linux defconfig fragments (`base`, `debug`, `kunit`)
* `drivers/`: `include/uapi/mftemp_uapi.h`, `virt_temp/`, `virt_gpio/`, `virt_wdt/`
* `dts/`: `microforge-virt.dtsi`, `microforge-virt-overlay.dts`, DT YAML bindings
* `userspace/`: CMake project: `libmfcommon`, `mfsensor`, `mfgpio`, `mfhealth`, `mfdiag`, `mflog`
* `services/`: CMake project: `mflogd`, `mfhwmond`, `mfhealthd`, `mfrecoverd`
* `tests/`: C negative/stress test, `pytest` QEMU suite, host unit tests, KUnit runner
* `scripts/`: build, DTB, QEMU launch, GDB debug, perf measurement, cleanup
* `configs/`: `versions.env`, `microforge_qemu_aarch64_defconfig`, `.clang-format`
* `docs/`: architecture, build/boot, drivers/DT, API, debugging/perf, testing, limitations
* `.github/workflows/`: CI pipeline definitions
