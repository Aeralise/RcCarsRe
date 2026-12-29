"""Write the original program icon (RT_GROUP_ICON 101 = 0x65, used by gmCreateWnd) from RCCARS.exe to an .ico
file for the rebuilt exe's resources. The file stays local like every other game asset.
    python -I tools\\extract_icon.py [..\\..\\RCCARS.exe] [res\\rccars.ico]
"""
import os
import struct
import sys

import pefile

RT_ICON, RT_GROUP_ICON = 3, 14


def resource(pe, rtype, rid):
    for t in pe.DIRECTORY_ENTRY_RESOURCE.entries:
        if t.id == rtype:
            for e in t.directory.entries:
                if e.id == rid:
                    d = e.directory.entries[0].data.struct
                    return pe.get_data(d.OffsetToData, d.Size)
    raise KeyError((rtype, rid))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, '..', '..', '..', 'RCCARS.exe')
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, '..', 'res', 'rccars.ico')
    pe = pefile.PE(exe)
    grp = resource(pe, RT_GROUP_ICON, 101)
    reserved, kind, count = struct.unpack_from('<HHH', grp)
    entries, images = [], []
    for i in range(count):
        w, h, colors, res, planes, bits, size, icon_id = struct.unpack_from('<BBBBHHIH', grp, 6 + i * 14)
        img = resource(pe, RT_ICON, icon_id)
        entries.append((w, h, colors, res, planes, bits, len(img)))
        images.append(img)
    offset = 6 + 16 * count
    data = struct.pack('<HHH', 0, 1, count)
    for (w, h, colors, res, planes, bits, size), img in zip(entries, images):
        data += struct.pack('<BBBBHHII', w, h, colors, res, planes, bits, size, offset)
        offset += size
    data += b''.join(images)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    open(out, 'wb').write(data)
    print('wrote %s (%d images)' % (out, count))


if __name__ == '__main__':
    main()
