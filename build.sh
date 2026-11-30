#!/bin/sh
# Builds one library, and the libraries in its DEPENDS, for one target.
#
#   ./build.sh <x86_64|armv7> <lib>        e.g. ./build.sh armv7 bus/i2c
#                                          or  ./build.sh x86_64 device/ltc297x
#
# Run it inside the build image:  docker/run.sh ./build.sh armv7 bus/i2c
# Output goes to out/<target>/{include,lib,bin}. See docs/DESIGN.md.
#
# DEPENDS lists every library the library links against, transitive ones
# included, one per line in link order (bus/pmbus before bus/i2c).
# A library compiles against its own include/ and those in its DEPENDS only.
#
# A device (device/<lib>) also has a CONTRACT file with the levels of the
# device contract it implements; on x86_64, test/contract.c checks them.
#
# COMMIT=<id> (docker/run.sh passes it) goes into <lib>_version(); without it,
# "unknown".
#
# No command whose failure matters runs inside $(...) or a pipeline without
# its status being checked: die there would only end a subshell.
set -eu

usage() {
	echo "usage: $0 <x86_64|armv7> <lib>    (lib is a path: bus/i2c)" >&2
	exit 2
}

die() {
	echo "build.sh: $*" >&2
	exit 1
}

step() {
	echo "== $*"
}

[ $# -eq 2 ] || usage
target=$1
lib=${2%/}

root=$(cd "$(dirname "$0")" && pwd) || die "cannot find the repository"
cd "$root"

case $target in
x86_64) cross= ;;
armv7) cross=arm-linux-gnueabihf- ;;
*) usage ;;
esac
cc=${cross}gcc
ar=${cross}ar
nm=${cross}nm
readelf=${cross}readelf
for tool in "$cc" "$ar" "$nm" "$readelf"; do
	command -v "$tool" >/dev/null 2>&1 || die "$tool not found (run it with docker/run.sh)"
done

warn="-std=c99 -pedantic -Wall -Wextra -Wconversion -Werror"
san="-g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all"

commit=${COMMIT:-unknown}
case $commit in
'' | *[!0-9A-Za-z.-]*) die "COMMIT '$commit' is not valid SemVer build metadata" ;;
esac

out=out/$target
mkdir -p "$out/include" "$out/lib" "$out/bin" "$out/obj"

# --- dependencies --------------------------------------------------------

# Sets rd_list: the DEPENDS of library $1, without comments or blank lines.
read_deps() {
	[ -d "$1" ] || die "$1: no such library"
	[ -f "$1/DEPENDS" ] || die "$1: missing DEPENDS"
	rd_list=$(sed -e 's/#.*//' -e 's/[[:space:]]//g' -e '/^$/d' "$1/DEPENDS") ||
		die "$1/DEPENDS: cannot read it"
}

read_deps "$lib"
deps=$rd_list

# A device includes transports only, never another device (ideas.md 3).
case $lib in
device/*)
	for dv_d in $deps; do
		case $dv_d in
		bus/*) ;;
		*) die "$lib/DEPENDS: $dv_d is not a transport (bus/...)" ;;
		esac
	done
	;;
esac

# Each dependency's own dependencies must come after it in the list.
dv_i=0
for dv_d in $deps; do
	dv_i=$((dv_i + 1))
	[ "$dv_d" != "$lib" ] || die "$lib/DEPENDS lists the library itself"
	dv_rest=$(printf '%s\n' "$deps" | sed -n "$((dv_i + 1)),\$p") ||
		die "$lib/DEPENDS: cannot read it"
	read_deps "$dv_d"
	for dv_dd in $rd_list; do
		case "
$dv_rest
" in
		*"
$dv_dd
"*) ;;
		*) die "$lib/DEPENDS: $dv_d needs $dv_dd, listed after it" ;;
		esac
	done
done

# Build order: dependencies from the last one, then the library.
order=
for dv_d in $deps; do
	order="$dv_d $order"
done
order="$order $lib"

# Sets ld_inc, ld_arcs and ld_srcs for library $1: -I flags, the .a files
# of its dependencies in link order, and its sources and theirs.
lib_deps() {
	read_deps "$1"
	ld_inc="-I$1/include"
	ld_arcs=
	ld_srcs="$1/src/*.c"
	for ld_d in $rd_list; do
		ld_inc="$ld_inc -I$ld_d/include"
		ld_arcs="$ld_arcs $out/lib/lib${ld_d##*/}.a"
		ld_srcs="$ld_srcs $ld_d/src/*.c"
		[ -f "$out/lib/lib${ld_d##*/}.a" ] || die "$1: $ld_d is not built"
	done
}

# --- checks --------------------------------------------------------------

# check_header <lib> <name> <dir for temporary files>; needs ld_inc.
check_header() {
	ch_l=$1
	ch_n=$2
	ch_tmp=$3
	ch_up=$(echo "$ch_n" | tr 'a-z' 'A-Z') || die "tr failed"
	ch_h=$ch_l/include/$ch_n.h

	[ -f "$ch_h" ] || die "$ch_h: missing"
	grep -q "^#ifndef DRIVERS_${ch_up}_H\$" "$ch_h" &&
		grep -q "^#define DRIVERS_${ch_up}_H\$" "$ch_h" ||
		die "$ch_h: include guard must be DRIVERS_${ch_up}_H"
	grep -q 'extern "C"' "$ch_h" || die "$ch_h: missing extern \"C\""

	# The header without comments, macros not expanded.
	$cc -fpreprocessed -dD -E -P -x c "$ch_h" >"$ch_tmp/header.txt" ||
		die "$ch_h: cannot strip comments"
	if grep -nw enum "$ch_tmp/header.txt"; then
		die "$ch_h: no enum in public headers"
	fi
	if grep -nE ':[[:space:]]*[A-Za-z0-9_]+[[:space:]]*[;,]' "$ch_tmp/header.txt"; then
		die "$ch_h: no bit-fields in public headers"
	fi
	if grep -nE 'typedef[[:space:]]+struct' "$ch_tmp/header.txt"; then
		die "$ch_h: structs have no typedef"
	fi

	# Macros the header adds to those of the system headers it includes.
	grep -E '^[[:space:]]*#[[:space:]]*include[[:space:]]*<' "$ch_h" \
		>"$ch_tmp/sys.h" || true
	$cc -dM -E -x c "$ch_tmp/sys.h" >"$ch_tmp/base.txt" ||
		die "$ch_h: cannot list the system macros"
	printf '#include "%s.h"\n' "$ch_n" >"$ch_tmp/full.c"
	$cc -dM -E $ld_inc -x c "$ch_tmp/full.c" >"$ch_tmp/full.txt" ||
		die "$ch_h: cannot list its macros"
	sort "$ch_tmp/base.txt" >"$ch_tmp/base.sorted"
	sort "$ch_tmp/full.txt" >"$ch_tmp/full.sorted"
	comm -13 "$ch_tmp/base.sorted" "$ch_tmp/full.sorted" >"$ch_tmp/new.txt" ||
		die "comm failed"
	if grep -E '^#define [A-Za-z_][A-Za-z0-9_]*\(' "$ch_tmp/new.txt"; then
		die "$ch_h: no function-like macros in public headers"
	fi

	ch_v=$(sed -n 1p "$ch_l/VERSION") || die "$ch_l/VERSION: cannot read it"
	echo "$ch_v" | grep -qE '^[0-9]+\.[0-9]+\.[0-9]+$' ||
		die "$ch_l/VERSION: '$ch_v' is not x.y.z"
	printf '#include "%s.h"\n%s_VERSION_MAJOR.%s_VERSION_MINOR.%s_VERSION_PATCH\n' \
		"$ch_n" "$ch_up" "$ch_up" "$ch_up" >"$ch_tmp/version.c"
	$cc -E -P $ld_inc -x c "$ch_tmp/version.c" >"$ch_tmp/version.txt" ||
		die "$ch_h: cannot read the version macros"
	ch_hv=$(tr -d ' \t' <"$ch_tmp/version.txt" | sed '/^$/d' | tail -n 1)
	[ "$ch_hv" = "$ch_v" ] || die "$ch_l: VERSION is $ch_v, header says $ch_hv"

	# Twice, to exercise the guard.
	printf '#include "%s.h"\n#include "%s.h"\n' "$ch_n" "$ch_n" >"$ch_tmp/alone.c"
	$cc -std=gnu90 -pedantic -Wall -Wextra -Werror -fsyntax-only $ld_inc \
		-x c "$ch_tmp/alone.c" || die "$ch_h: does not build alone with -std=gnu90"

	ch_cxx=
	for ch_c in ${cross}g++ g++ arm-linux-gnueabihf-g++; do
		if command -v "$ch_c" >/dev/null 2>&1; then
			ch_cxx=$ch_c
			break
		fi
	done
	if [ -n "$ch_cxx" ]; then
		$ch_cxx -std=c++98 -pedantic -Wall -Wextra -Werror -fsyntax-only \
			$ld_inc -x c++ "$ch_tmp/alone.c" || die "$ch_h: does not build as C++"
		echo "   header: gnu90 ok, C++ ok ($ch_cxx), version $ch_v"
	else
		echo "   header: gnu90 ok, C++ SKIPPED (no g++), version $ch_v"
	fi
}

# check_symbols <archive> <dir for temporary files>; needs ld_arcs.
# Every undefined symbol must come from glibc, pthread, libgcc's __aeabi_*,
# or a dependency.
check_symbols() {
	cs_a=$1
	cs_tmp=$2
	cs_allowed=$cs_tmp/allowed.txt

	: >"$cs_allowed"
	for cs_so in libc.so.6 libpthread.so.0; do
		cs_f=$($cc -print-file-name=$cs_so) || die "$cc -print-file-name failed"
		[ -f "$cs_f" ] || die "$cs_so not found in the toolchain sysroot"
		$nm -D --defined-only "$cs_f" >"$cs_tmp/nm.txt" || die "nm -D $cs_f failed"
		awk 'NF >= 3 { sub(/@.*/, "", $3); print $3 }' "$cs_tmp/nm.txt" >>"$cs_allowed"
	done
	[ -s "$cs_allowed" ] || die "no symbols read from glibc"
	for cs_d in $ld_arcs; do
		$nm -g --defined-only "$cs_d" >"$cs_tmp/nm.txt" || die "nm $cs_d failed"
		awk 'NF == 3 { print $3 }' "$cs_tmp/nm.txt" >>"$cs_allowed"
	done

	$nm -u "$cs_a" >"$cs_tmp/undef.txt" || die "nm -u $cs_a failed"
	awk '$1 == "U" { print $2 }' "$cs_tmp/undef.txt" | sort -u >"$cs_tmp/undef.sorted"
	cs_bad=
	while read -r cs_s; do
		case $cs_s in
		__aeabi_*) continue ;;
		esac
		grep -qxF "$cs_s" "$cs_allowed" || cs_bad="$cs_bad $cs_s"
	done <"$cs_tmp/undef.sorted"
	[ -z "$cs_bad" ] || die "$cs_a: undefined symbols outside glibc/pthread:$cs_bad"
	echo "   nm -u: $(tr '\n' ' ' <"$cs_tmp/undef.sorted")"
}

# check_hardfloat <file> <dir for temporary files>
check_hardfloat() {
	$readelf -A "$1" >"$2/attr.txt" || die "readelf -A $1 failed"
	hf_members=$(grep -c '^File: ' "$2/attr.txt" || true)
	[ "$hf_members" -gt 0 ] || hf_members=1
	hf_vfp=$(grep -c 'Tag_ABI_VFP_args: VFP registers' "$2/attr.txt" || true)
	[ "$hf_vfp" -eq "$hf_members" ] || die "$1: not hard-float (Tag_ABI_VFP_args)"
	echo "   readelf -A ${1##*/}: Tag_ABI_VFP_args: VFP registers"
}

# check_contract <lib> <name> <dir for temporary files>; needs ld_inc and
# ld_arcs. Compiles test/contract.c with the levels listed in <lib>/CONTRACT,
# links it against the library and runs it: a signature or field that
# drifted, a missing function, or one that does not refuse an empty
# instance, fails here.
check_contract() {
	ct_l=$1
	ct_n=$2
	ct_tmp=$3
	ct_up=$(echo "$ct_n" | tr 'a-z' 'A-Z') || die "tr failed"
	ct_bus=
	ct_levels=
	ct_defs=
	sed -e 's/#.*//' -e '/^[[:space:]]*$/d' "$ct_l/CONTRACT" >"$ct_tmp/contract.lst" ||
		die "$ct_l/CONTRACT: cannot read it"
	while read -r ct_k ct_v ct_extra; do
		[ -z "$ct_extra" ] || die "$ct_l/CONTRACT: bad line '$ct_k $ct_v $ct_extra'"
		case $ct_k in
		bus)
			case $ct_v in
			pmbus | i2c | spi | mmio) ct_bus=$ct_v ;;
			*) die "$ct_l/CONTRACT: unknown bus '$ct_v'" ;;
			esac
			;;
		registers | values | block)
			[ -z "$ct_v" ] || die "$ct_l/CONTRACT: bad line '$ct_k $ct_v'"
			ct_levels="$ct_levels $ct_k"
			ct_defs="$ct_defs -DCONTRACT_$(echo "$ct_k" | tr 'a-z' 'A-Z')"
			;;
		*) die "$ct_l/CONTRACT: unknown level '$ct_k'" ;;
		esac
	done <"$ct_tmp/contract.lst"
	case $ct_bus in
	'') die "$ct_l/CONTRACT: missing the 'bus' line" ;;
	pmbus) ct_defs="$ct_defs -DCONTRACT_BUS=i2c -DCONTRACT_PMBUS -DCONTRACT_I2C_FIELDS" ;;
	i2c) ct_defs="$ct_defs -DCONTRACT_BUS=i2c -DCONTRACT_I2C_FIELDS" ;;
	spi) ct_defs="$ct_defs -DCONTRACT_BUS=spi -DCONTRACT_SPI" ;;
	*) ct_defs="$ct_defs -DCONTRACT_BUS=$ct_bus" ;;
	esac
	case "$ct_bus $ct_levels " in
	pmbus*) ;;
	*" block "*) die "$ct_l/CONTRACT: the block level is for bus pmbus only" ;;
	esac
	$cc $warn -pedantic-errors $ld_inc \
		"-DCONTRACT_PREFIX=$ct_n" "-DCONTRACT_UPPER=$ct_up" \
		"-DCONTRACT_HEADER=\"$ct_n.h\"" $ct_defs \
		test/contract.c "$out/lib/lib$ct_n.a" $ld_arcs -lpthread \
		-o "$ct_tmp/contract" ||
		die "$ct_l: does not follow the device contract (test/contract.c)"
	run "$ct_tmp/contract.txt" "$ct_tmp/contract"
	echo "   contract: init$ct_levels (bus $ct_bus)"
}

# run <log> <command...>
run() {
	rn_log=$1
	shift
	if "$@" >"$rn_log" 2>&1; then
		echo "   PASS  $*"
	else
		echo "   FAIL  $*"
		cat "$rn_log"
		exit 1
	fi
}

# --- build ---------------------------------------------------------------

build_lib() {
	bl_l=$1
	bl_n=${bl_l##*/}
	bl_objs=$out/obj/$bl_n

	step "$bl_n ($target, commit $commit)"
	[ -d "$bl_l/src" ] || die "$bl_l: missing src/"
	[ -f "$bl_l/VERSION" ] || die "$bl_l: missing VERSION"
	[ -f "$bl_l/CHANGELOG.md" ] || die "$bl_l: missing CHANGELOG.md"
	case $bl_l in
	device/*)
		[ -f "$bl_l/CONTRACT" ] || die "$bl_l: missing CONTRACT (see test/contract.c)"
		;;
	esac

	lib_deps "$bl_l"
	rm -rf "$bl_objs"
	mkdir -p "$bl_objs"
	check_header "$bl_l" "$bl_n" "$bl_objs"
	cp "$bl_l/include/$bl_n.h" "$out/include/" || die "cannot copy the header"

	for bl_s in "$bl_l"/src/*.c; do
		[ -f "$bl_s" ] || die "$bl_l: no sources in src/"
		bl_o=${bl_s##*/}
		$cc $warn -O2 $ld_inc "-DBUILD_COMMIT=\"$commit\"" \
			-c "$bl_s" -o "$bl_objs/${bl_o%.c}.o" || die "$bl_s: does not build"
	done
	rm -f "$out/lib/lib$bl_n.a"
	$ar rcs "$out/lib/lib$bl_n.a" "$bl_objs"/*.o || die "ar failed"
	echo "   $out/lib/lib$bl_n.a"

	if [ "$target" = armv7 ]; then
		check_symbols "$out/lib/lib$bl_n.a" "$bl_objs"
		check_hardfloat "$out/lib/lib$bl_n.a" "$bl_objs"
	fi
	case $bl_l in
	device/*)
		# docs/DESIGN.md: test/contract.c, once per device, on x86_64.
		if [ "$target" = x86_64 ]; then
			check_contract "$bl_l" "$bl_n" "$bl_objs"
		fi
		;;
	esac

	bl_t=$bl_l/test/test_$bl_n.c
	if [ ! -f "$bl_t" ]; then
		echo "   no PC tests (no test/test_$bl_n.c)"
		return
	fi
	bl_log=$bl_objs/last_run.txt
	if [ "$target" = x86_64 ]; then
		$cc $warn $san $ld_inc "-DBUILD_COMMIT=\"$commit\"" \
			"$bl_t" $ld_srcs -lpthread -o "$bl_objs/test_${bl_n}_san" ||
			die "$bl_t: does not build with the sanitizers"
		run "$bl_log" "$bl_objs/test_${bl_n}_san"
		$cc $warn -O2 $ld_inc "$bl_t" "$out/lib/lib$bl_n.a" $ld_arcs \
			-lpthread -o "$bl_objs/test_$bl_n" || die "$bl_t: does not link"
		run "$bl_log" "$bl_objs/test_$bl_n"
	else
		$cc $warn -O2 $ld_inc "$bl_t" "$out/lib/lib$bl_n.a" $ld_arcs \
			-lpthread -o "$bl_objs/test_$bl_n" || die "$bl_t: does not link"
		run "$bl_log" qemu-arm "$bl_objs/test_$bl_n"
	fi
}

build_board() {
	bb_l=$1
	bb_n=${bb_l##*/}
	bb_b=$bb_l/board/${bb_n}_check.c
	bb_objs=$out/obj/$bb_n
	bb_bin=$out/bin/${bb_n}_check

	if [ ! -f "$bb_b" ]; then
		echo "   no board program ($bb_b)"
		return
	fi
	step "${bb_n}_check ($target)"
	lib_deps "$bb_l"
	if [ "$target" = x86_64 ]; then
		# PC build, for the sanitizers. It is not run here: it would
		# touch whatever bus this machine has.
		$cc $warn $san $ld_inc "-DBUILD_COMMIT=\"$commit\"" \
			"$bb_b" $ld_srcs -lpthread -o "$bb_bin" || die "$bb_b: does not build"
		echo "   $bb_bin (ASan + UBSan)"
		return
	fi

	bb_libs="$out/lib/lib$bb_n.a $ld_arcs"
	$cc $warn -O2 $ld_inc "$bb_b" $bb_libs -lpthread -o "$bb_bin" ||
		die "$bb_b: does not build"
	$cc $warn -O2 -static $ld_inc "$bb_b" $bb_libs -lpthread \
		-o "${bb_bin}_static" || die "$bb_b: does not build static"
	check_hardfloat "$bb_bin" "$bb_objs"
	check_hardfloat "${bb_bin}_static" "$bb_objs"
	# One pair of sum files per library, replaced atomically.
	(
		cd "$out/bin" &&
		sha256sum "${bb_n}_check" "${bb_n}_check_static" >"${bb_n}_check.SHA256SUMS.tmp" &&
		md5sum "${bb_n}_check" "${bb_n}_check_static" >"${bb_n}_check.MD5SUMS.tmp" &&
		mv "${bb_n}_check.SHA256SUMS.tmp" "${bb_n}_check.SHA256SUMS" &&
		mv "${bb_n}_check.MD5SUMS.tmp" "${bb_n}_check.MD5SUMS"
	) || die "cannot write the checksums"
	sed 's/^/   md5 /' "$out/bin/${bb_n}_check.MD5SUMS"
}

for l in $order; do
	build_lib "$l"
done
build_board "$lib"
step "done: $lib for $target"
