"""The Steam Deck / Linux package (new, 2026-11-17; _re\\research\\reimpl\\linux.md 10): out\\linux\\deck\\ with the Linux
build (out\\linux\\RcCarsRe), the launcher tools\\deck\\rccarsre.sh and tools\\deck\\README_DECK.md, and the same as
out\\linux\\rccarsre-deck.tar.gz with the executable flags set (a plain copy from Windows loses them). No game data and
nothing derived from it goes in. Usage: python tools\\make_deck.py"""
import os
import shutil
import sys
import tarfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'out', 'linux')
FILES = [(os.path.join(OUT, 'RcCarsRe'), 'RcCarsRe', 0o755),
         (os.path.join(ROOT, 'tools', 'deck', 'rccarsre.sh'), 'rccarsre.sh', 0o755),
         (os.path.join(ROOT, 'tools', 'deck', 'README_DECK.md'), 'README_DECK.md', 0o644)]


def main():
    deck = os.path.join(OUT, 'deck')
    os.makedirs(deck, exist_ok=True)
    for src, name, _ in FILES:
        if not os.path.isfile(src):
            sys.exit('missing ' + src)
        shutil.copyfile(src, os.path.join(deck, name))
    tgz = os.path.join(OUT, 'rccarsre-deck.tar.gz')
    with tarfile.open(tgz, 'w:gz') as t:
        for src, name, mode in FILES:
            info = t.gettarinfo(src, arcname='RcCarsRe/' + name)
            info.mode = mode
            info.uid = info.gid = 1000
            info.uname = info.gname = 'deck'
            with open(src, 'rb') as f:
                t.addfile(info, f)
    print('package', deck, 'and', tgz, os.path.getsize(tgz), 'bytes')


if __name__ == '__main__':
    main()
