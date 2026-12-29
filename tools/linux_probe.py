"""Linux compile probe of the rebuild (new, 2026-11-17; _re\\research\\reimpl\\linux.md).

Compiles every game source of build_vulkan.bat's SRC line (with the SDL3 platform files in place of the Win32 ones,
as build_game_sdl.bat) for x86_64 Linux with Zig's clang (`zig cc -target x86_64-linux-gnu.2.31 -c`, the objects
into out\\linux\\obj; -fsyntax-only fails in zig 0.17.1's cache on Windows),
with compat\\linux on the include path (the Win32 base types only, no system functions), and sorts the errors:
  - a header that Linux does not have (dsound.h, dshow.h, winsock2.h ...): the module needs a replacement;
  - Win32 functions / identifiers / types still used: the port's work list per file.
Writes the table to --out (default _re\\research\\linux\\probe.txt) and prints the summary.

Usage: python tools\\linux_probe.py [--zig <zig.exe>] [--out <file>] [--jobs N] [files...]"""
import argparse
import collections
import concurrent.futures
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
DEFZIG = os.path.join(ROOT, '..', 'tools', 'zig', 'zig-x86_64-windows-0.17.1', 'zig.exe')
TARGET = 'x86_64-linux-gnu.2.31'      # glibc 2.31 = Debian 11, the Steam Linux Runtime 3 "sniper" base


def game_sources():
    with open(os.path.join(ROOT, 'build_vulkan.bat')) as f:
        for line in f:
            if line.startswith('set SRC='):
                src = line[len('set SRC='):].split()
                break
        else:
            sys.exit('no SRC line in build_vulkan.bat')
    rep = {'src\\plat\\plat_win32.c': 'src\\plat\\plat_sdl.c', 'src\\render\\vkwin32.c': 'src\\render\\vksdl.c',
           'src\\plat\\platsys_win32.c': 'src\\plat\\platsys_posix.c',
           'src\\core\\inpdi.c': 'src\\core\\inpdi_sdl.c', 'src\\modern\\padspk.c': 'src\\modern\\padspk_sdl.c'}
    drop = {'src\\plat\\platdisp_win32.c'}      # (its functions are in platsys_posix.c on Linux)
    # (the SDL3 build's sound: build_game_sdl.bat adds them)
    return [rep.get(s, s) for s in src if s not in drop] + ['src\\sound\\sndmix.c', 'src\\sound\\sndmix_sdl.c', 'src\\sound\\musmix.c',
                                                                 'src\\plat\\sha256.c']


def flags():
    inc = ['compat/linux', 'include', 'third_party/lua/src', 'third_party/vulkan/include', 'third_party/volk',
           'third_party/sdl3/include', 'third_party/openxr/sdk/include', 'third_party/dr_libs', 'third_party/stb', 'third_party/stb_headers']
    f = ['cc', '-target', TARGET, '-std=gnu11', '-w', '-ferror-limit=0', '-DRCRE_PLAT_SDL',
         '-D_GNU_SOURCE', '-fms-extensions', '-include', 'msvc.h']
    for i in inc:
        f += ['-I', os.path.join(ROOT, i)]
    return f


PAT = [
    ('header', re.compile(r"fatal error: '([^']+)' file not found")),
    ('function', re.compile(r"error: call to undeclared (?:library )?function '([^']+)'")),
    ('identifier', re.compile(r"error: use of undeclared identifier '([^']+)'")),
    ('type', re.compile(r"error: unknown type name '([^']+)'")),
]


CACHE = os.path.join(ROOT, 'out', 'linux', 'zigcache')


def zigenv():
    # the compiler's caches stay in out\\linux (nothing in %LOCALAPPDATA%)
    e = dict(os.environ)
    e['ZIG_GLOBAL_CACHE_DIR'] = CACHE
    e['ZIG_LOCAL_CACHE_DIR'] = CACHE
    return e


def probe(zig, src):
    name = os.path.splitext(src.replace('\\', '_').replace('/', '_'))[0] + '.o'
    obj = os.path.join(ROOT, 'out', 'linux', 'obj', name)
    os.makedirs(os.path.dirname(obj), exist_ok=True)
    if os.path.exists(obj):
        os.remove(obj)
    p = subprocess.run([zig] + flags() + ['-c', '-o', obj, os.path.join(ROOT, src)], capture_output=True,
                       text=True, cwd=ROOT, env=zigenv())
    found = collections.OrderedDict((k, []) for k, _ in PAT)
    other = []
    for line in p.stderr.splitlines():
        if 'error' not in line:
            continue
        for k, rx in PAT:
            m = rx.search(line)
            if m:
                if m.group(1) not in found[k]:
                    found[k].append(m.group(1))
                break
        else:
            other.append(line.split('error: ', 1)[-1].strip())
    return src, p.returncode, found, other


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--zig', default=DEFZIG)
    ap.add_argument('--out', default=os.path.join(ROOT, '..', 'research', 'linux', 'probe.txt'))
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    ap.add_argument('files', nargs='*')
    a = ap.parse_args()
    files = a.files or game_sources()
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        res = list(ex.map(lambda s: probe(a.zig, s), files))
    ok = [r for r in res if r[1] == 0]
    lines = ['Linux compile probe (%s, zig cc -c, compat\\linux): %i of %i sources compile' %
             (TARGET, len(ok), len(res)), '']
    headers = collections.Counter()
    names = collections.Counter()
    for src, rc, found, other in res:
        for h in found['header']:
            headers[h] += 1
        for k in ('function', 'identifier', 'type'):
            for n in found[k]:
                names[n] += 1
    lines.append('missing headers (files): ' + ', '.join('%s (%i)' % kv for kv in headers.most_common()))
    lines.append('')
    lines.append('Win32 / MSVC names still used (files): ' + ', '.join('%s (%i)' % kv for kv in names.most_common()))
    lines.append('')
    for src, rc, found, other in sorted(res, key=lambda r: r[0]):
        if rc == 0:
            lines.append('ok    %s' % src)
            continue
        parts = []
        for k, v in found.items():
            if v:
                parts.append('%s: %s' % (k, ' '.join(v)))
        if other and not found['header']:
            parts.append('other: %i (%s)' % (len(other), other[0][:100]))
        lines.append('FAIL  %s  %s' % (src, '; '.join(parts)))
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, 'w') as f:
        f.write('\n'.join(lines) + '\n')
    print('\n'.join(lines[:5]))
    print('written', os.path.abspath(a.out))


if __name__ == '__main__':
    main()
