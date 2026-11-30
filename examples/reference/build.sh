#!/bin/sh
# Builds the example against the libraries already in out/<target>/, only
# to check that it compiles and links. It is not a library and goes into
# no package.
#
#   docker/run.sh ./build.sh <target> device/ltc297x
#   docker/run.sh ./build.sh <target> device/max31730
#   docker/run.sh ./build.sh <target> device/tps6287
#   docker/run.sh ./build.sh <target> device/sx1509b
#   docker/run.sh ./build.sh <target> device/ad5593r
#   docker/run.sh ./build.sh <target> device/ads7953
#   docker/run.sh ./build.sh <target> device/emc2305
#   docker/run.sh ./build.sh <target> device/si5351
#   docker/run.sh ./build.sh <target> device/m24c64
#   docker/run.sh ./build.sh <target> device/ad5710r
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
libs="libltc297x.a libmax31730.a libtps6287.a libsx1509b.a libad5593r.a
libads7953.a libemc2305.a libsi5351.a libm24c64.a libad5710r.a libpmbus.a
libi2c.a libspi.a"
for a in $libs; do
	[ -f "$out/lib/$a" ] || {
		echo "$out/lib/$a missing: run ./build.sh $1 device/<chip> first" >&2
		exit 1
	}
done
mkdir -p "$out/examples"

# Link order: devices, then their transports (pmbus before i2c), pthread;
# archives by path (ideas.md 7).
$cc -std=c99 -pedantic -Wall -Wextra -Wconversion -Werror -O2 \
	-I"$out/include" \
	"$here/main.c" "$here/board.c" \
	"$here/power.c" "$here/thermal.c" "$here/vcore.c" \
	"$here/gpio.c" "$here/analog.c" "$here/adc.c" "$here/fans.c" \
	"$here/clocks.c" "$here/eeprom.c" "$here/dac.c" \
	"$out/lib/libltc297x.a" "$out/lib/libmax31730.a" \
	"$out/lib/libtps6287.a" "$out/lib/libsx1509b.a" \
	"$out/lib/libad5593r.a" "$out/lib/libads7953.a" \
	"$out/lib/libemc2305.a" "$out/lib/libsi5351.a" \
	"$out/lib/libm24c64.a" "$out/lib/libad5710r.a" \
	"$out/lib/libpmbus.a" "$out/lib/libi2c.a" "$out/lib/libspi.a" \
	-lpthread -o "$out/examples/reference"
echo "$out/examples/reference"
