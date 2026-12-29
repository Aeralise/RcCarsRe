"""Pixel difference of two frame dump folders (or two images): per common frame_NNNN.bmp the mean absolute
difference (0..255 per channel), the largest channel difference, the share of pixels differing by more than 8 and
whether they are bit-identical. --heat <dir> writes a difference image per frame (x4, clamped).
--noise <dir>: a second run of <a>'s renderer; the pixels where the two runs of the same renderer differ (the game's
own run-to-run noise: wall-clock animations) are left out of the measure, grown by 2 pixels, and counted apart.
Usage: python imgdiff.py <a> <b> [--heat <dir>] [--noise <a2>]"""
import os
import sys

from PIL import Image, ImageChops, ImageFilter


def stats(pa, pb, heat=None, pn=None):
    a = Image.open(pa).convert('RGB')
    b = Image.open(pb).convert('RGB')
    if a.size != b.size:
        return 'size %s vs %s' % (a.size, b.size)
    d = ImageChops.difference(a, b)
    mask = None
    excluded = 0
    if pn and os.path.isfile(pn):
        n = Image.open(pn).convert('RGB')
        mask = ImageChops.difference(a, n).convert('L').point(lambda v: 255 if v > 0 else 0)
        mask = mask.filter(ImageFilter.MaxFilter(5))
        excluded = mask.histogram()[255]
        keep = mask.point(lambda v: 0 if v else 255)
        d = Image.composite(d, Image.new('RGB', d.size), keep)
    hist = d.histogram()
    npx = a.size[0] * a.size[1] - excluded
    total = 0
    mx = 0
    for ch in range(3):
        h = hist[ch * 256:(ch + 1) * 256]
        for v, c in enumerate(h):
            total += v * c
            if c and v:
                mx = max(mx, v)
    g = d.convert('L').point(lambda v: 255 if v > 8 else 0)
    big = g.histogram()[255]
    if heat:
        d.point(lambda v: min(255, v * 4)).save(heat)
    s = 'mean %.3f  max %3d  >8: %.3f%%  %s' % (total / (3.0 * max(npx, 1)), mx, 100.0 * big / max(npx, 1),
                                               'IDENTICAL' if mx == 0 else '')
    if mask is not None:
        s += '  (noise mask %.2f%% left out)' % (100.0 * excluded / (a.size[0] * a.size[1]))
    return s


def main():
    args = sys.argv[1:]
    heat = noise = None
    if '--heat' in args:
        i = args.index('--heat')
        heat = args[i + 1]
        del args[i:i + 2]
        os.makedirs(heat, exist_ok=True)
    if '--noise' in args:
        i = args.index('--noise')
        noise = args[i + 1]
        del args[i:i + 2]
    a, b = args
    if os.path.isfile(a):
        print(stats(a, b, os.path.join(heat, 'diff.png') if heat else None, noise))
        return
    names = sorted(set(f for f in os.listdir(a) if f.endswith('.bmp')) & set(os.listdir(b)))
    if not names:
        print('no common frames')
    for f in names:
        print(f, stats(os.path.join(a, f), os.path.join(b, f),
                       os.path.join(heat, f.replace('.bmp', '.png')) if heat else None,
                       os.path.join(noise, f) if noise else None))


if __name__ == '__main__':
    main()
