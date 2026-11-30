#!/usr/bin/env python3
"""Expected register rows of both models, from device/ltc297x/REGISTROS.md,
by rules written here and independent of src/regs.h.

    python3 device/ltc297x/test/gen_rows.py > rows.c

and paste rows.c over the rows_2975/rows_2972 tables of test_ltc297x.c when
REGISTROS.md changes. The build does not run it."""
import os, re, sys

R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'REGISTROS.md')
txt = open(R).read()

def rows(section_start, section_end):
    s = txt[txt.index(section_start):]
    s = s[:s.index(section_end)]
    out = []
    for l in s.split('\n'):
        m = re.match(r'^\| `0x([0-9A-F]{2})` \| (\w+) \| ([^|]+)\| (\d+) \| ([YN]) \| ([^|]+)\| ([^|]+)\| ([^|]+)\| ([YN—-]?) *\| ([^|]*)\|', l)
        if m:
            out.append(dict(code=int(m.group(1), 16), name=m.group(2), trans=m.group(3).strip(),
                            size=int(m.group(4)), paged=m.group(5) == 'Y', fmt=m.group(6).strip(),
                            unit=m.group(7).strip(), ee=m.group(9).strip() == 'Y', eff=m.group(10).strip()))
    return out

t75 = rows('| Código | Nombre | Trans.', 'Notas de la tabla:')
t72new = rows('#### Comandos nuevos del LTC2972', '#### Comandos presentes en los dos')
assert len(t75) == 130, len(t75)
assert len(t72new) == 6, len(t72new)

F = dict(R=0x1, W=0x2, SEND=0x4, BLOCK=0x8, L11=0x10, L16=0x20, SCALED=0x30,
         SIGNED=0x100, LIVE=0x200, EFFECT=0x400, DANGER=0x800, NVM=0x1000,
         NVM_WRITE=0x2000, SLOW=0x4000, READ_EFFECT=0x8000, CLEARS=0x10000,
         PAGE_ALL=0x40000, CONTEXT=0x80000)

# Section 9 REG_DANGER list, plus every manufacturer-reserved command.
DANGER = {'MFR_EE_ERASE', 'MFR_EE_UNLOCK', 'MFR_EE_DATA', 'MFR_I2C_BASE_ADDRESS',
          'MFR_COMMAND_PLUS', 'MFR_DATA_PLUS0', 'MFR_DATA_PLUS1', 'RESTORE_USER_ALL',
          'STORE_USER_ALL', 'MFR_FAULT_LOG_CLEAR', 'MFR_FAULT_LOG_STORE', 'WRITE_PROTECT',
          'MFR_CONFIG_ALL_LTC2975', 'MFR_CONFIG_ALL_LTC2972',
          'MFR_FAULT_LOG_RESTORE'}          # review M2: locks the fault log RAM
SIGNED = {0xbb, 0xc3, 0xf6}                 # section 3: "con signo"

def flags(r):
    f = 0
    tr, e = r['trans'], r['eff']
    if tr.startswith('R/W'):
        f |= F['R'] | F['W']
    elif tr == 'send byte':
        f |= F['SEND']
    elif tr == 'R block':
        f |= F['R'] | F['BLOCK']
    else:
        f |= F['R']
    fmt = r['fmt']
    if fmt == 'L11': f |= F['L11']
    elif fmt == 'L16': f |= F['L16']
    elif fmt == 'CF': f |= F['SCALED']
    if r['code'] in SIGNED and fmt == 'CF': f |= F['SIGNED']
    writable = f & (F['W'] | F['SEND'])
    if r['ee'] and (f & F['W']): f |= F['NVM']
    # Section 4 legend: SAL and PROT change an output or a protection; an
    # ALERTB warning is an output pin; a calibration changes a measurement.
    if writable and re.search(r'\bSAL\b|PROT|ALERTB|Cambia|cambia', e): f |= F['EFFECT']
    if writable and 'OCU(' in e: f |= F['SLOW']
    if writable and re.match(r'^EE\b|; EE\b|^EE:', e): f |= F['NVM_WRITE']
    if writable and 'BORRA' in e: f |= F['CLEARS']
    if 'LEE*' in e: f |= F['READ_EFFECT']
    if 'FF' in re.split(r'[;, ]+', e): f |= F['PAGE_ALL']
    # Changes by itself: VIVO, status that is set and cleared, peaks.
    if 'VIVO' in e or r['name'].startswith('STATUS_') or re.search(r'se borra|ídem|pegajos', e) and not writable:
        f |= F['LIVE']
    if re.search(r'[Rr]eserved|recomendación: no escribir', e) or r['name'] in DANGER:
        f |= F['DANGER']
    return f

OVERRIDES = {
    # MFR_COMMON, MFR_FAULT_LOG_STATUS: chip state, changes by itself.
    0xef: ('|', F['LIVE']), 0xed: ('|', F['LIVE']),
    # OPERATION: off->on clears latched faults and peaks (6.3, review M2).
    0x01: ('|', F['CLEARS']),
    # MFR_DAC: the servo moves it (review M2).
    0xe0: ('|', F['LIVE']),
    # MFR_FAULT_LOG_RESTORE locks the fault log RAM (review M2).
    0xeb: ('|', F['CLEARS']),
    # MFR_EIN_CONFIG: hd slows ADC-measured faults (column text).
    0xc1: ('|', F['EFFECT']),
    # MFR_DATA_PLUS1: "Ídem para el host 1", the effects of MFR_DATA_PLUS0.
    0xca: ('|', F['READ_EFFECT'] | F['SLOW']),
}

def fix(r, f):
    if r['code'] in OVERRIDES:
        op, v = OVERRIDES[r['code']]
        f |= v
    return f

def model(m):
    out = []
    for r in t75:
        r = dict(r)
        c = r['code']
        # 0xB5: MFR_FIRST_FAULT in the LTC2972 (its own table); in the LTC2975
        # a real chip NACKs MFR_LTC_RESERVED_1 and the library leaves it out (D17).
        if c == 0xb5: continue
        if m == 72:
            if c in (0x46, 0x47, 0x4b, 0x4c): continue
            if c in (0xd0, 0xd1, 0xd9, 0xda): r['name'] = r['name'].replace('LTC2975', 'LTC2972')
            if c == 0x4a: r['ee'] = False                     # D72-2
        f = fix(r, flags(r))
        if m == 72 and c == 0xfa: f |= F['CONTEXT']            # scale by imon_sel
        pages = 0
        if r['paged']: pages = 0x0f if m == 75 else 0x03
        if m == 72 and c in (0x89, 0x97, 0xc4, 0xc5, 0xc6, 0xc7): pages = 0x01   # P14
        out.append((c, r['name'], r['size'], pages, f))
    if m == 72:
        for r in t72new:
            f = fix(r, flags(r))
            out.append((r['code'], r['name'], r['size'], 0x03 if r['paged'] else 0, f))
    return sorted(out)

def fstr(f):
    parts = []
    fmt = f & 0xf0
    if fmt: parts.append({0x10: 'X_L11', 0x20: 'X_L16', 0x30: 'X_SCALED'}[fmt])
    for k in ('R', 'W', 'SEND', 'BLOCK', 'SIGNED', 'LIVE', 'EFFECT', 'DANGER', 'NVM',
              'NVM_WRITE', 'SLOW', 'READ_EFFECT', 'CLEARS', 'PAGE_ALL', 'CONTEXT'):
        if f & F[k]: parts.append('X_' + k)
    return ' | '.join(parts) if parts else '0'

for m in (75, 72):
    rs = model(m)
    print('/* LTC29%d: %d rows */' % (m, len(rs)))
    print('static const struct row rows_29%d[] = {' % m)
    for c, n, s, p, f in rs:
        print('\t{ 0x%02x, "%s", %d, 0x%02x, %s },' % (c, n, s, p, fstr(f)))
    print('};')
