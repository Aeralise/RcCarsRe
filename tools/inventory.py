"""Function inventory and reconstruction progress for RCCARS.exe.
    python -I tools\\inventory.py            writes inventory.csv and prints the summary

Regions (from the call graph: nothing at or above 0x535c70 calls back into game code except the CRT entry
calling WinMain): game code 0x401000-0x535c70, then statically linked libraries (D3DX8, libjpeg, MSVC6 CRT).
A function counts as reconstructed when a source file under src\\ names its address as "@ 0x...".
"""
import csv
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
RE_DIR = os.path.dirname(ROOT)
GAME_END = 0x535c70
LIB_RANGES = ((0x535c70, 0x539f60, 'd3dx8'), (0x539f60, 0x546000, 'libjpeg'), (0x546000, 0x554000, 'crt'))


def region(addr):
    if addr < GAME_END:
        return 'game'
    for lo, hi, name in LIB_RANGES:
        if lo <= addr < hi:
            return name
    return 'other'


def load_names():
    names = {}
    path = os.path.join(RE_DIR, 'symbols.csv')
    for row in csv.DictReader(open(path, encoding='utf-8')):
        names[int(row['address'], 16)] = row['name']
    path = os.path.join(RE_DIR, 'exports_exe.txt')
    if os.path.exists(path):
        for line in open(path, encoding='utf-8', errors='replace'):
            parts = line.split()
            if len(parts) >= 3 and parts[0].startswith('0x'):
                names.setdefault(int(parts[0], 16), parts[2].lstrip('_').split('@')[0])
    return names


def reconstructed():
    done = {}
    for dirpath, _, files in os.walk(os.path.join(ROOT, 'src')):
        for f in files:
            if f.endswith(('.c', '.cpp', '.h')):
                rel = os.path.relpath(os.path.join(dirpath, f), ROOT)
                for m in re.finditer(r'@ 0x([0-9a-fA-F]+)', open(os.path.join(dirpath, f), encoding='utf-8').read()):
                    done[int(m.group(1), 16)] = rel
    return done


def main():
    rows = list(csv.DictReader(open(os.path.join(RE_DIR, 'ghidra_out', 'functions.csv'), encoding='utf-8')))
    names = load_names()
    done = reconstructed()
    out = []
    totals = {}
    for r in rows:
        a, size = int(r['address'], 16), int(r['size'])
        reg = region(a)
        name = names.get(a, r['name'])
        src = done.get(a, '')
        out.append((a, size, reg, name, src))
        t = totals.setdefault(reg, [0, 0, 0, 0])
        t[0] += 1
        t[1] += size
        if src:
            t[2] += 1
            t[3] += size
    with open(os.path.join(ROOT, 'inventory.csv'), 'w', newline='', encoding='utf-8') as f:
        w = csv.writer(f)
        w.writerow(['address', 'size', 'region', 'name', 'source'])
        for a, size, reg, name, src in sorted(out):
            w.writerow(['0x%06x' % a, size, reg, name, src])
    for reg, (n, b, dn, db) in sorted(totals.items()):
        print('%-8s %5d functions %8d bytes   reconstructed %4d functions %7d bytes (%.2f%%)'
              % (reg, n, b, dn, db, 100.0 * db / max(b, 1)))
    missing = [a for a in done if a not in {o[0] for o in out}]
    if missing:
        print('addresses in src not in the inventory:', ', '.join('0x%x' % a for a in missing))


if __name__ == '__main__':
    main()
