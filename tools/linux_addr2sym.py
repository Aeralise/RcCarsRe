"""Resolves the addresses of a Linux crash / stall report (new, 2026-11-17; _re\\research\\reimpl\\linux.md 11).

The Linux build's crash handler (src\\plat\\crash_posix.c) writes glibc's backtrace into game_dbg.log: the exe's frames
as `.../RcCarsRe(+0x1e8d60)[0x11e8d60]` or `.../RcCarsRe[0x11e8d60]` (no -rdynamic, so no names), the libraries'
as `libc.so.6(+0x27741)[...]`, plus `instruction 0x...` and the exe's /proc/self/maps lines. systemd-coredump's
`#0  0x00000000011e8d60 noiseCreate (RcCarsRe + 0x1e8d60)` lines work too.

This script finds those addresses and names the function (+offset) from the build's map (out\\linux\\RcCarsRe.map or
out\\linux\\syms\\RcCarsRe_<id>.map: the log's "Build date: ... (id <id>)" picks it), and - when llvm-symbolizer is
found (C:\\Program Files\\LLVM\\bin) and the build's ELF copy exists (out\\linux\\syms\\RcCarsRe_<id>.elf, line
tables since 2026-11-17) - the source file and line.

Usage: python tools\\linux_addr2sym.py <game_dbg.log or coredump text> [--map <map>] [--elf <elf>]"""
import argparse
import bisect
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'out', 'linux')


def load_map(path):
    addrs, rows = [], []
    with open(path) as f:
        for line in f:
            if line.startswith('#'):
                continue
            a, s, n = line.split(None, 2)
            addrs.append(int(a, 16))
            rows.append((int(a, 16), int(s, 16), n.strip()))
    return addrs, rows


def name_of(addrs, rows, a):
    i = bisect.bisect_right(addrs, a) - 1
    if i < 0:
        return None
    base, size, n = rows[i]
    if size and a >= base + size + 16:
        return None
    return '%s+0x%x' % (n, a - base)


def symbolizer():
    for p in (shutil.which('llvm-symbolizer'), r'C:\Program Files\LLVM\bin\llvm-symbolizer.exe'):
        if p and os.path.isfile(p):
            return p
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('log')
    ap.add_argument('--map')
    ap.add_argument('--elf')
    a = ap.parse_args()
    text = open(a.log, encoding='utf-8', errors='replace').read()
    m = re.search(r'\(id (\d{8}-\d{6})\)', text)
    bid = m.group(1) if m else None
    mp = a.map or (os.path.join(OUT, 'syms', 'RcCarsRe_%s.map' % bid) if bid else None)
    if not mp or not os.path.isfile(mp):
        if bid:
            print('note: no map of build %s, the current out\\linux\\RcCarsRe.map is used (may not match)' % bid)
        mp = os.path.join(OUT, 'RcCarsRe.map')
    elf = a.elf or (os.path.join(OUT, 'syms', 'RcCarsRe_%s.elf' % bid) if bid else None)
    if not elf or not os.path.isfile(elf):
        elf = None
    addrs, rows = load_map(mp)
    print('map', mp, '; elf', elf or '(none: no source lines)', '; build id', bid or '(not in the log)')
    # the exe's load address (0 for the non-PIE ELF zig makes; taken from the maps lines when it is a PIE)
    pie = rows and rows[0][0] < 0x400000
    base = 0
    if pie:
        mm = re.search(r'map ([0-9a-f]+)-[0-9a-f]+ r..p 00000000 ', text)
        base = int(mm.group(1), 16) if mm else 0
    found = []
    for line in text.splitlines():
        hits = re.findall(r'RcCarsRe\(\+0x([0-9a-f]+)\)|RcCarsRe\[0x([0-9a-f]+)\]|instruction 0x([0-9a-f]+)|'
                          r'#\d+\s+0x([0-9a-f]+) .*\(RcCarsRe \+', line)
        for h in hits:
            v = next(x for x in h if x)
            addr = int(v, 16)
            if h[0] and not pie and addr < 0x400000:
                addr += 0x1000000 if rows and rows[0][0] >= 0x1000000 else 0
            if pie:
                addr = addr - base if addr >= base and base else addr
            found.append((line.strip(), addr))
    if not found:
        print('no RcCarsRe addresses in', a.log)
        return 1
    sym = symbolizer() if elf else None
    lines = {}
    if sym:
        q = '\n'.join('0x%x' % ad for _, ad in found) + '\n'
        p = subprocess.run([sym, '--obj=' + elf, '--functions=linkage', '--inlining'], input=q, capture_output=True,
                           text=True)
        blocks = p.stdout.strip().split('\n\n')
        for (_, ad), b in zip(found, blocks):
            lines[ad] = ' | '.join(l.strip() for l in b.splitlines()[1::2])
    for l, ad in found:
        print('0x%x  %-40s %s' % (ad, name_of(addrs, rows, ad) or '?', lines.get(ad, '')))
        print('      <- ' + l[:150])
    return 0


if __name__ == '__main__':
    sys.exit(main())
