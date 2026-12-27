# Build and Boot Instructions

1. Ensure the repository lives on your **native WSL2 ext4 filesystem** (`~/microforge-linux`).
2. Run `./scripts/inspect_env.sh` and install missing dependencies printed by `./scripts/fetch_deps.sh --print-apt`.
3. Clone Buildroot: `./scripts/fetch_deps.sh`.
4. Build the distribution: `./scripts/build.sh` (optional flags: `--debug`, `--kunit`, `--jobs N`).
5. Generate the QEMU-matched Device Tree: `./scripts/build_dtb.sh`.
6. Boot in QEMU: `./scripts/run_qemu.sh` (login: `root` / `microforge`; exit QEMU: `poweroff` or `Ctrl-A X`).

## Reproducible Docker Build

```bash
docker compose build
docker compose run --rm builder ./scripts/fetch_deps.sh
docker compose run --rm builder ./scripts/build.sh
docker compose run --rm builder ./scripts/build_dtb.sh
```
