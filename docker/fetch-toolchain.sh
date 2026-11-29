#!/bin/sh
# Downloads the GCC 4.8.3 Linaro 2014.04 tarball into docker/toolchain/.
#
# releases.linaro.org is offline, so it comes from the Wayback Machine snapshot
# of the original URL. The SHA-256 below belongs to a copy whose PGP signature
# was verified against the Linaro Toolchain Builder key
# (873D 6A08 B28A 5167 B466 D9D4 D478 7780 8F42 7EAF).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
name=gcc-linaro-arm-linux-gnueabihf-4.8-2014.04_linux.tar.xz
sha256=2b4b29bcfed26948b654088aabbd7e5357691f66f0ba4864df63b2c00f054152
url="https://web.archive.org/web/20150501075450id_/http://releases.linaro.org/14.04/components/toolchain/binaries/$name"

mkdir -p "$here/toolchain"
cd "$here/toolchain"

if [ ! -f "$name" ]; then
    curl -fsSL --retry 3 -o "$name" "$url"
fi

echo "$sha256  $name" | sha256sum -c -
