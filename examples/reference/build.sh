#!/bin/sh
# Builds the example against the libraries already in out/<target>/, only
# to check that it compiles and links. It is not a library and goes into
# no package.
#
#   docker/run.sh ./build.sh <target> device/ltc297x
#   docker/run.sh examples/reference/build.sh <x86_64|armv7>
#
# Output: out/<target>/examples/reference (not run here).
set -eu

[ $# -eq 1 ] || { echo "usage: $0 <x86_64|armv7>" >&2; exit 2; }
case $1 in
x86_64) cc=gcc ;;
armv7) cc=arm-linux-gnueabihf-gcc ;;
*) echo "usage: $0 <x86_64|armv7>" >&2; exit 2 ;;
esac

root=$(cd "$(dirname "$0")/../.." && pwd)
here=$root/examples/reference
out=$root/out/$1
for a in libltc297x.a libpmbus.a libi2c.a; do
	[ -f "$out/lib/$a" ] || {
		echo "$out/lib/$a missing: run ./build.sh $1 device/ltc297x first" >&2
		exit 1
	}
done
mkdir -p "$out/examples"

# Link order: device, pmbus, i2c, pthread; archives by path (ideas.md 7).
$cc -std=c99 -pedantic -Wall -Wextra -Wconversion -Werror -O2 \
	-I"$out/include" "$here/main.c" "$here/board.c" "$here/power.c" \
	"$out/lib/libltc297x.a" "$out/lib/libpmbus.a" "$out/lib/libi2c.a" \
	-lpthread -o "$out/examples/reference"
echo "$out/examples/reference"
