#!/bin/sh
# Prints the expected register table of test/test_sx1509b.c from section 3
# of REGISTROS.md, with rules of its own (not the library's):
#
#   name      the datasheet name split into words (RegLEDDriverEnableB ->
#             Reg LED Driver Enable B, RegTOn0 -> Reg T On 0), in capitals,
#             joined by '_'
#   R         every register (REGISTROS.md section 8)
#   W         every L/E but R
#   LIVE      VIVO in Efectos
#   READ_EFFECT  LEE-BORRA
#   CLEARS    W1C, BORRA-EV or RESET
#   EFFECT    writable, and PIN, PIN*, NINT, OSC, OSCIO, PROTO or RESET in
#             Efectos, or RegHighInput (section 8)
#   DANGER    RESET or TEST
#
# Not run by build.sh. Usage: sh test/rows_from_registros.sh [REGISTROS.md]
set -eu

src=${1:-$(dirname "$0")/../REGISTROS.md}

awk -F'|' '
function ident(s,    out, i, c, p, n) {
	out = ""
	for (i = 1; i <= length(s); i++) {
		c = substr(s, i, 1)
		p = i > 1 ? substr(s, i - 1, 1) : ""
		n = i < length(s) ? substr(s, i + 1, 1) : ""
		if (p != "" &&
		    ((c ~ /[A-Z]/ && p ~ /[a-z0-9]/) ||
		     (c ~ /[A-Z]/ && p ~ /[A-Z]/ && n ~ /[a-z]/) ||
		     (c ~ /[0-9]/ && p ~ /[A-Za-z]/)))
			out = out "_"
		out = out toupper(c)
	}
	return out
}
/^## 3\./ { on = 1; next }
/^## 4\./ { on = 0 }
on && /^\| `0x/ {
	code = $2; gsub(/[ `]/, "", code)
	name = $3; gsub(/ /, "", name)
	le = $4; gsub(/ /, "", le)
	eff = $8
	f = "X_R"
	w = le != "R"
	if (w)
		f = f " | X_W"
	reset = eff ~ /(^|[^A-Z])RESET/
	if (w && (eff ~ /PIN/ || eff ~ /NINT/ || eff ~ /OSC/ || eff ~ /PROTO/ ||
		  reset || name ~ /^RegHighInput/))
		f = f " | X_EFFECT"
	if (eff ~ /VIVO/)
		f = f " | X_LIVE"
	if (eff ~ /LEE-BORRA/)
		f = f " | X_READ_EFFECT"
	if (eff ~ /W1C/ || eff ~ /BORRA-EV/ || reset)
		f = f " | X_CLEARS"
	if (reset || eff ~ /TEST/)
		f = f " | X_DANGER"
	printf "\t{ %s, \"%s\", %s },\n", tolower(code), ident(name), f
	rows++
}
END { printf "/* %d rows */\n", rows }
' "$src"
