#!/usr/bin/env python3
"""Expected register rows of the EMC2305, from device/emc2305/REGISTROS.md,
by rules written here and independent of src/emc2305.c.

    python3 device/emc2305/test/gen_rows.py > rows.c

and paste rows.c over the rows table of test_emc2305.c when REGISTROS.md
changes. The build does not run it.

Rules (the decisions of the project on top of REGISTROS.md):
- one row per value of the table of section 4: a row of size 1, or a pair
  of rows L/H (low and high byte of a 13-bit value), which is one value of
  size 2 at the even address of the pair;
- name: the datasheet name without " Low Byte"/" High Byte", in capitals,
  every run of other characters one '_';
- R when L/E has an R, W when it is R/W (a pair: both rows);
- format: Drive -> SCALED, unit "%"; Tach -> the chip's TACH and CONTEXT,
  unit "RPM"; anything else RAW, unit "";
- VIVO -> LIVE; BORRA -> READ_EFFECT (either row of a pair);
- writable with PIN, MODO, WDT or LOCK -> DANGER and EFFECT;
  writable with VENT or ALERT -> EFFECT.
"""
import os, re

R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'REGISTROS.md')
txt = open(R, encoding='utf-8').read()
s4 = txt[txt.index('## 4. Tabla completa de registros'):]
s4 = s4[:s4.index('## 5. ')]

lines = []
for l in s4.split('\n'):
    m = re.match(r'^\| `0x([0-9A-F]{2})` \| ([^|]+) \| (R/W|R) \| (1|L|H) \| '
                 r'(\w+) \| ([^|]+) \| [^|]+ \| [^|]+ \| ([^|]+) \| [^|]+ \|$', l)
    if m:
        lines.append((int(m.group(1), 16), m.group(2).strip(), m.group(3),
                      m.group(4), m.group(5), m.group(6).strip(),
                      [t.strip().split(' ')[0] for t in m.group(7).split(';')]))
assert len(lines) == 90, len(lines)

def name_of(n):
    n = re.sub(r' (Low|High) Byte$', '', n, flags=re.I)
    return re.sub(r'[^A-Z0-9]+', '_', n.upper()).strip('_')

rows = []
i = 0
while i < len(lines):
    code, name, access, size, fmt, unit, tags = lines[i]
    if size == '1':
        group = [lines[i]]
        i += 1
    else:
        nxt = lines[i + 1]
        assert code % 2 == 0 and nxt[0] == code + 1 and \
            {size, nxt[3]} == {'L', 'H'} and nxt[4] == fmt, (code, name)
        assert name_of(nxt[1]) == name_of(name), (name, nxt[1])
        group = [lines[i], nxt]
        i += 2
    tags = set(t for g in group for t in g[6])
    w = all(g[2] == 'R/W' for g in group)
    flags = ['X_R']
    if w:
        flags.append('X_W')
    if fmt == 'Drive':
        flags.append('X_SCALED')
        u = 'U_PCT'
    elif fmt == 'Tach':
        flags += ['X_TACH', 'X_CONTEXT']
        u = 'U_RPM'
    else:
        u = 'U_NONE'
    if 'VIVO' in tags:
        flags.append('X_LIVE')
    if 'BORRA' in tags:
        flags.append('X_READ_EFFECT')
    danger = w and bool(tags & {'PIN', 'MODO', 'WDT', 'LOCK'})
    if danger or (w and tags & {'VENT', 'ALERT'}):
        flags.append('X_EFFECT')
    if danger:
        flags.append('X_DANGER')
    rows.append((code, name_of(name), u, len(group), flags))

assert len(rows) == 75, len(rows)
print('/* %d rows */' % len(rows))
print('static const struct row rows[] = {')
for code, name, u, size, flags in rows:
    print('\t{ 0x%02x, "%s", %s, %d, %s },' % (code, name, u, size,
                                             ' | '.join(flags)))
print('};')
