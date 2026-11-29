# Build environment for the driver libraries.
#
#   - GCC 4.8.3 Linaro 2014.04 (arm-linux-gnueabihf): the firmware compiler.
#   - Host GCC with ASan and UBSan, for the PC tests.
#   - qemu-user, to run ARM binaries on the PC.
#
# The Linaro tarball must be in toolchain/ (see fetch-toolchain.sh): Linaro's
# release archive is offline, so it is not downloaded during the build.
FROM ubuntu:26.04

ENV DEBIAN_FRONTEND=noninteractive

# The Linaro binaries are 32-bit: they need the i386 runtime.
RUN dpkg --add-architecture i386 \
 && apt-get update \
 && apt-get install -y --no-install-recommends \
      ca-certificates xz-utils make file binutils gcc libc6-dev \
      libc6:i386 libstdc++6:i386 zlib1g:i386 \
      qemu-user \
 && rm -rf /var/lib/apt/lists/*

ARG LINARO_TARBALL=gcc-linaro-arm-linux-gnueabihf-4.8-2014.04_linux.tar.xz
ARG LINARO_SHA256=2b4b29bcfed26948b654088aabbd7e5357691f66f0ba4864df63b2c00f054152

RUN --mount=type=bind,source=toolchain,target=/toolchain \
    echo "${LINARO_SHA256}  /toolchain/${LINARO_TARBALL}" | sha256sum -c - \
 && mkdir -p /opt/linaro \
 && tar -xf "/toolchain/${LINARO_TARBALL}" -C /opt/linaro --strip-components=1 \
      --no-same-owner

# QEMU_LD_PREFIX lets qemu-arm find the target's dynamic loader and libc.
ENV PATH=/opt/linaro/bin:$PATH \
    QEMU_LD_PREFIX=/opt/linaro/arm-linux-gnueabihf/libc

WORKDIR /work
