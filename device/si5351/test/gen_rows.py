#!/usr/bin/env python3
"""Expected register rows of the Si5351, from device/si5351/REGISTROS.md,
by rules written here and independent of src/si5351.c.

    python3 device/si5351/test/gen_rows.py > rows.c

and paste rows.c over the rows table of test_si5351.c when REGISTROS.md
changes. The build does not run it.

Rules (the decisions of the project on top of REGISTROS.md):
- one row per register of the table of section 3, size 1, unit "",
  format RAW, pages 0;
- name: the Identificador column;
- R always, W when L/E is R/W;
- VIVO -> LIVE; BORRA -> CLEARS;
- writable with INTR, RELOJ, SALIDA, RESET or BORRA -> EFFECT;
- writable with RELOJ, SALIDA or RESET -> DANGER.
"""
import os, re

R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'REGISTROS.md')
txt = open(R, encoding='utf-8').read()
s3 = txt[txt.index('## 3. Tabla completa de registros'):]
s3 = s3[:s3.index('## 4. ')]

rows = []
for l in s3.split('\n'):
    m = re.match(r'^\| (\d+) \| `0x([0-9A-F]{2})` \| `([A-Z0-9_]+)` \| '
                 r'[^|]+ \| (R/W|R) \| [^|]+ \| ([^|]+) \| \d+ \|$', l)
    if not m:
        continue
    code = int(m.group(1))
    assert code == int(m.group(2), 16), l
    tags = set(t.strip().split(' ')[0] for t in m.group(5).split(';'))
    w = m.group(4) == 'R/W'
    flags = ['X_R']
    if w:
        flags.append('X_W')
    if 'VIVO' in tags:
        flags.append('X_LIVE')
    if w and tags & {'INTR', 'RELOJ', 'SALIDA', 'RESET', 'BORRA'}:
        flags.append('X_EFFECT')
    if w and tags & {'RELOJ', 'SALIDA', 'RESET'}:
        flags.append('X_DANGER')
    if 'BORRA' in tags:
        flags.append('X_CLEARS')
    rows.append((code, m.group(3), flags))

assert len(rows) == 108, len(rows)
print('/* %d rows */' % len(rows))
print('static const struct row rows[] = {')
for code, name, flags in rows:
    print('\t{ %d, "%s", %s },' % (code, name, ' | '.join(flags)))
print('};')
