#!/usr/bin/env python3
"""Expected register rows of the AD5710R, from device/ad5710r/REGISTROS.md,
by rules written here and independent of src/ad5710r.c.

    python3 device/ad5710r/test/gen_rows.py > /tmp/rows.c

(outside the repository) and paste /tmp/rows.c over the t_rows table of
test_ad5710r.c when REGISTROS.md changes. The build does not run it.

Rules (the decisions of the project on top of REGISTROS.md):
- one row per register of the table of section 3, unit "", format RAW,
  pages 0, size from the Tam. column;
- name: the Identificador column; code: the Dir. column;
- R when L/E has R, W when L/E has W;
- VIVO -> LIVE; BORRA -> CLEARS;
- SALIDA or RESET -> EFFECT;
- SALIDA, RESET or TRAMA -> DANGER;
- RESET -> CLEARS too (a software reset clears every register).
"""
import os, re

R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'REGISTROS.md')
txt = open(R, encoding='utf-8').read()
s3 = txt[txt.index('## 3. Tabla completa de registros'):]
s3 = s3[:s3.index('## 4. ')]

rows = []
for l in s3.split('\n'):
    m = re.match(r'^\| `0x([0-9A-F]{2})` \| `([A-Z0-9_]+)` \| ([12]) \| '
                 r'(R/W|R|W) \| `0x[0-9A-F]+` \| ([^|]+) \| [0-9]+ \|$', l)
    if not m:
        continue
    code = int(m.group(1), 16)
    tags = set(t.strip() for t in m.group(5).split(';'))
    acc = m.group(4)
    flags = []
    if 'R' in acc:
        flags.append('X_R')
    if 'W' in acc:
        flags.append('X_W')
    if 'VIVO' in tags:
        flags.append('X_LIVE')
    if tags & {'SALIDA', 'RESET'}:
        flags.append('X_EFFECT')
    if tags & {'SALIDA', 'RESET', 'TRAMA'}:
        flags.append('X_DANGER')
    if tags & {'BORRA', 'RESET'}:
        flags.append('X_CLEARS')
    rows.append((code, m.group(2), int(m.group(3)), flags))

assert len(rows) == 47, len(rows)
print('/* %d rows */' % len(rows))
print('static const struct t_row t_rows[] = {')
for code, name, size, flags in rows:
    print('\t{ 0x%02X, "%s", %d, %s },' % (code, name, size, ' | '.join(flags)))
print('};')
