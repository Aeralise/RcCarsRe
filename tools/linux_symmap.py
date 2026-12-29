"""The Linux build's symbol map (new, 2026-11-17; _re\\research\\reimpl\\linux.md 11): the function symbols of the ELF's
.symtab (static functions too) as `address size name` lines sorted by address -> out\\linux\\RcCarsRe.map. Called by
tools\\build_linux.py after the link; tools\\linux_addr2sym.py reads it. Only Python's standard library (no
pyelftools): ELF64 little-endian, as zig cc makes it.

Usage: python tools\\linux_symmap.py <elf> <map>"""
import struct
import sys


def functions(path):
    d = open(path, 'rb').read()
    if d[:4] != b'\x7fELF' or d[4] != 2 or d[5] != 1:
        raise ValueError('not a 64-bit little-endian ELF: ' + path)
    shoff, = struct.unpack_from('<Q', d, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from('<HHH', d, 0x3a)
    secs = [struct.unpack_from('<IIQQQQIIQQ', d, shoff + i * shentsize) for i in range(shnum)]
    out = []
    for s in secs:
        if s[1] != 2:               # SHT_SYMTAB
            continue
        strsec = secs[s[6]]         # sh_link: its string table
        off, size, ent = s[4], s[5], s[9] or 24
        for i in range(size // ent):
            name, info, other, shndx, value, sz = struct.unpack_from('<IBBHQQ', d, off + i * ent)
            if info & 0xf != 2 or not value:    # STT_FUNC with an address
                continue
            p = strsec[4] + name
            out.append((value, sz, d[p:d.index(b'\0', p)].decode('latin-1')))
    etype, = struct.unpack_from('<H', d, 16)
    return sorted(set(out)), etype


def write_map(elf, path):
    fns, etype = functions(elf)
    with open(path, 'w', newline='\n') as f:
        f.write('# %s: %d functions, ELF type %d (%s)\n' % (elf, len(fns), etype,
                                                           'ET_EXEC: absolute addresses' if etype == 2 else
                                                           'ET_DYN: offsets from the load address'))
        for a, s, n in fns:
            f.write('%016x %8x %s\n' % (a, s, n))
    return len(fns)


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    print(write_map(sys.argv[1], sys.argv[2]), 'functions')
