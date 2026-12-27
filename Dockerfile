# MicroForge Linux: Reproducible Buildroot Build Container
# Pin image digest via `docker pull ubuntu:24.04` -> replace tag with @sha256:... for strict lock.
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential ca-certificates libncurses-dev libssl-dev libelf-dev \
    libfdt-dev zlib1g-dev bc bison flex cpio rsync unzip file perl git \
    wget curl cmake pkg-config python3 python3-pytest python3-yaml \
    qemu-system-arm qemu-utils device-tree-compiler gdb-multiarch \
    clang-format e2fsprogs locales patch bzip2 xz-utils \
    && locale-gen en_US.UTF-8 \
    && rm -rf /var/lib/apt/lists/*

ENV LANG=en_US.UTF-8 LC_ALL=en_US.UTF-8
ARG UID=1000
ARG GID=1000
RUN groupadd -g "${GID}" builder && useradd -m -u "${UID}" -g "${GID}" -s /bin/bash builder
RUN mkdir -p /work/dl && chown -R builder:builder /work
USER builder
WORKDIR /work
