# Debugging & Performance Measurement

## GDB Kernel Debugging

1. Build with debug symbols: `./scripts/build.sh --debug`
2. Terminal 1: `./scripts/run_qemu.sh --debug` (adds `nokaslr` and `-gdb tcp::1234 -S`)
3. Terminal 2: `./scripts/debug_qemu.sh` (loads `vmlinux` and connects `gdb-multiarch`)
4. Inspect module load addresses inside guest: `cat /sys/module/virt_temp/sections/.text`

## Performance Measurements

Run `./scripts/measure_perf.sh` on your target WSL2 host. It writes a timestamped `perf-report-*.md` with wall-clock boot time, guest `/proc/uptime` at `[MICROFORGE-READY]`, `/proc/meminfo`, `lsmod`, `mfhealth --json`, and `mf_test_drivers` results.
