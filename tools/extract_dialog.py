"""Decode a dialog resource (DLGTEMPLATE or DLGTEMPLATEEX) from a PE file into an .rc DIALOGEX statement, for
the rebuilt exe's resources (local only, like the icon).
    python -I tools\\extract_dialog.py PE_FILE DIALOG_ID [NEW_ID] [OUT.rc]
"""
import struct
import sys

import pefile

CLASSES = {0x80: 'BUTTON', 0x81: 'EDIT', 0x82: 'STATIC', 0x83: 'LISTBOX', 0x84: 'SCROLLBAR', 0x85: 'COMBOBOX'}


def sz_or_ord(d, p):
    w = struct.unpack_from('<H', d, p)[0]
    if w == 0:
        return '', p + 2
    if w == 0xffff:
        return struct.unpack_from('<H', d, p + 2)[0], p + 4
    end = p
    while struct.unpack_from('<H', d, end)[0]:
        end += 2
    return d[p:end].decode('utf-16-le'), end + 2


def quote(s):
    return '"%s"' % str(s).replace('"', '""')


def decode(d, new_id):
    ex = struct.unpack_from('<HH', d, 0) == (1, 0xffff)
    lines = []
    if ex:
        _, _, help_id, exstyle, style, n, x, y, cx, cy = struct.unpack_from('<HHIIIHhhhh', d, 0)
        p = 26
    else:
        style, exstyle, n, x, y, cx, cy = struct.unpack_from('<IIHhhhh', d, 0)
        p = 18
    menu, p = sz_or_ord(d, p)
    cls, p = sz_or_ord(d, p)
    title, p = sz_or_ord(d, p)
    font = None
    if style & 0x40:                                        # DS_SETFONT
        if ex:
            size, weight, italic, charset = struct.unpack_from('<HHBB', d, p)
            p += 6
        else:
            size = struct.unpack_from('<H', d, p)[0]
            weight, italic, charset = 400, 0, 1
            p += 2
        face, p = sz_or_ord(d, p)
        font = (size, face, weight, italic, charset)
    lines.append('%s DIALOGEX %d, %d, %d, %d' % (new_id, x, y, cx, cy))
    lines.append('STYLE 0x%08x' % style)
    if exstyle:
        lines.append('EXSTYLE 0x%08x' % exstyle)
    if title:
        lines.append('CAPTION %s' % quote(title))
    if font:
        lines.append('FONT %d, %s, %d, %d, %d' % (font[0], quote(font[1]), font[2], font[3], font[4]))
    lines.append('BEGIN')
    for _ in range(n):
        p = (p + 3) & ~3
        if ex:
            help_id, exstyle_c, style_c, x, y, cx, cy, cid = struct.unpack_from('<IIIhhhhI', d, p)
            p += 24
        else:
            style_c, exstyle_c, x, y, cx, cy, cid = struct.unpack_from('<IIhhhhH', d, p)
            p += 18
        ccls, p = sz_or_ord(d, p)
        text, p = sz_or_ord(d, p)
        extra = struct.unpack_from('<H', d, p)[0]
        p += 2 + extra
        ccls = CLASSES.get(ccls, ccls) if isinstance(ccls, int) else ccls
        text = ('%d' % text) if isinstance(text, int) else quote(text)
        lines.append('    CONTROL %s, %d, %s, 0x%08x, %d, %d, %d, %d, 0x%08x' %
                     (text, cid, quote(ccls), style_c, x, y, cx, cy, exstyle_c))
    lines.append('END')
    return '\n'.join(lines) + '\n'


def main():
    pe = pefile.PE(sys.argv[1])
    did = int(sys.argv[2], 0)
    new_id = sys.argv[3] if len(sys.argv) > 3 else str(did)
    for t in pe.DIRECTORY_ENTRY_RESOURCE.entries:
        if t.id == 5:
            for e in t.directory.entries:
                if e.id == did:
                    r = e.directory.entries[0].data.struct
                    text = decode(pe.get_data(r.OffsetToData, r.Size), new_id)
                    if len(sys.argv) > 4:
                        open(sys.argv[4], 'w', encoding='utf-8').write(text)
                    print(text)
                    return
    raise SystemExit('dialog %d not found' % did)


if __name__ == '__main__':
    main()
