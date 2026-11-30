#!/usr/bin/env python3
"""Expected register rows of the AD5593R, from device/ad5593r/REGISTROS.md,
by rules written here and independent of src/ad5593r.c.

    python3 device/ad5593r/test/gen_rows.py > rows.c

and paste rows.c over the rows table of test_ad5593r.c when REGISTROS.md
changes. The build does not run it.

Rules (the decisions of the project on top of REGISTROS.md):
- one row per control register of the table of section 4: the rows with a
  single write pointer 0x00-0x0F (DAC_WR, a pointer mode, is not one);
- code: the write pointer; name as in the table; size 2; unit "";
- R when the table gives a read pointer, W when R/W has a W;
- EFFECT when its effects have FUN, SAL, REF, PD, LOCK or RST, or it is in
  the table of section 7.1 (a pin starts to drive its line): it changes an
  output or the function of a pin. CONV alone (ADC_SEQ) is not one;
- DANGER when it reconfigures the chip: its effects have FUN, REF, PD,
  LOCK or RST, or it is a *_CONFIG register in the table of section 7.1
  (it changes how a pin drives). The data of the outputs (GPIO_OUTPUT,
  also in 7.1, and LDAC_MODE) is EFFECT alone: normal operation;
- LIVE when its effects say it changes by itself ("cambia solo");
- CLEARS when its effects have RST: the reset clears every register, like
  REG_RESET of device/sx1509b.
"""
import os, re

R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'REGISTROS.md')
txt = open(R, encoding='utf-8').read()

def section(start, end):
    s = txt[txt.index(start):]
    return s[:s.index(end)]

s4 = section('## 4. Tabla completa de registros', '### Formatos de lectura')
s71 = section('### 7.1 Un pin empieza a manejar la línea', '### 7.2')

drives = set(re.findall(r'^\| `(\w+)`', s71, re.M))
assert drives == {'DAC_CONFIG', 'GPIO_CONFIG', 'GPIO_OPENDRAIN_CONFIG',
                  'GPIO_OUTPUT', 'PD_REF_CTRL', 'SW_RESET'}, drives

rows = []
for l in s4.split('\n'):
    m = re.match(r'^\| `0x([0-9A-F]{2})` \| (`0x[0-9A-F]{2}`|—) \| `(\w+)` \| '
                 r'(R/W|W|R) \| (\d+) \| `0x[0-9A-F]{4}` \| ([^|]+)\|', l)
    if not m:
        continue
    code = int(m.group(1), 16)
    name, access, size, eff = m.group(3), m.group(4), int(m.group(5)), m.group(6)
    flags = []
    if m.group(2) != '—':
        flags.append('X_R')
    if 'W' in access:
        flags.append('X_W')
    config = re.search(r'`(FUN|REF|PD|LOCK|RST)`', eff) or \
        (name in drives and name.endswith('_CONFIG'))
    if 'cambia solo' in eff:
        flags.append('X_LIVE')
    if config or '`SAL`' in eff or name in drives:
        flags.append('X_EFFECT')
    if config:
        flags.append('X_DANGER')
    if '`RST`' in eff:
        flags.append('X_CLEARS')
    rows.append((code, name, size, flags))

assert len(rows) == 14, len(rows)
print('/* %d rows */' % len(rows))
print('static const struct row rows[] = {')
for code, name, size, flags in rows:
    print('\t{ 0x%x, "%s", %d, %s },' % (code, name, size, ' | '.join(flags)))
print('};')
