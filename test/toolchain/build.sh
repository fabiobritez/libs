#!/bin/sh
# Builds toolchain_check for the board (dynamic and static) and for the PC,
# and runs the three of them here before anything goes to the board.
#
# Run it inside the build image:  docker/run.sh test/toolchain/build.sh
set -eu

cd "$(dirname "$0")"
mkdir -p out

flags="-std=c99 -pedantic -Wall -Wextra -Wconversion -Werror -O2"
src=toolchain_check.c

arm-linux-gnueabihf-gcc $flags $src -lpthread -o out/toolchain_check
arm-linux-gnueabihf-gcc $flags -static $src -lpthread -o out/toolchain_check_static
gcc $flags -g -fsanitize=address,undefined $src -lpthread -o out/toolchain_check_pc

for run in "out/toolchain_check_pc" "qemu-arm out/toolchain_check" \
           "qemu-arm out/toolchain_check_static"; do
    if $run >out/last_run.txt 2>&1; then
        echo "PASS  $run"
    else
        echo "FAIL  $run"
        cat out/last_run.txt
        exit 1
    fi
done
rm -f out/last_run.txt

cd out
sha256sum toolchain_check toolchain_check_static >SHA256SUMS
md5sum toolchain_check toolchain_check_static >MD5SUMS
cat SHA256SUMS
