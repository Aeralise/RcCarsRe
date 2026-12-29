"""A level's per-face collision info as an external .cdtf file (a test aid of the map loader's step
CONVERT_LOCALCDT, 0x48d990 / src\\phys\\collide.c collLoadCdtf): the COLL object's face bits (chunks 0x349f, the
entries' face counts, and 0x1500, the bits) of a level database written in the file format the original reads:
four dwords 'CDTF', '   1', '   0', 'CDTF', the entries' count, then per entry its (faces - 1) / 8 + 1 bytes, the
place rounded up to 4 after each.
    python -I tools\\sb2cdtf.py <level.sb> <out.cdtf>
"""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'scripts'))
import crschunk  # noqa: E402


def main():
    src, dst = sys.argv[1:3]
    tree = crschunk.parse(open(src, 'rb').read())
    coll = [c for c, _ in crschunk.iter_objs(tree, 'COLL') if c.get(0x9f) is not None][0]   # (the one with the grid)
    faces = coll.get(0x9f)
    bits = coll.get(0x00, crschunk.BLOB) or [k for k in coll.children if k.kind != crschunk.OBJ and k.id == 0x00][0]
    nf = faces.dwords()
    raw = bits.raw
    out = bytearray(struct.pack('<4I', 0x43445446, 0x31202020, 0x30202020, 0x43445446))
    out += struct.pack('<I', len(nf))
    p = 0
    for n in nf:
        f = n - 1
        ln = int(f / 8) + 1                 # (a signed division, as the original's: 0 faces take 1 byte)
        out += raw[p:p + ln]
        p += ln
        while len(out) & 3:
            out += b'\0'
    open(dst, 'wb').write(out)
    print('%s: %d entries, %d bytes of face bits -> %s (%d bytes)' % (src, len(nf), p, dst, len(out)))


if __name__ == '__main__':
    main()
