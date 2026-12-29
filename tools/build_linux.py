"""The Linux build of the rebuilt game (new, 2026-11-17; _re\\research\\reimpl\\linux.md 9): out\\linux\\RcCarsRe, an
x86_64 Linux ELF, cross-compiled here with Zig (_re\\tools\\zig, `zig cc -target x86_64-linux-gnu.2.31`).

The sources are build_vulkan.bat's SRC line with the SDL3 platform files in place of the Win32 ones (as
build_game_sdl.bat: plat_sdl.c, vksdl.c, inpdi_sdl.c, padspk_sdl.c), the POSIX system layer (platsys_posix.c), no
Direct3D 11 / VR / Win32 display files (d8d3d11.c, vr.c, platdisp_win32.c out; vr_none.c in), the SDL build's
sound (sndmix.c, sndmix_sdl.c, musmix.c), sha256.c, the resources as C arrays (tools\\linux_res.py -> out\\linux\\gen\\
platres.c) and Lua 5.4 (the files build_vulkan.bat compiles). Linked against out\\linux\\sdl3\\libSDL3.so.0 (the link-time
stand-in of tools\\build_sdl3_linux.bat: at run time the system's / Steam Runtime's libSDL3.so.0), libm, libdl,
pthreads; rpath $ORIGIN (an SDL3 of our own next to the exe would be taken first).

Usage: python tools\\build_linux.py [--jobs N] [--warnings]   (warnings: listed; otherwise counted)"""
import argparse
import concurrent.futures
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
ZIG = os.path.join(ROOT, '..', 'tools', 'zig', 'zig-x86_64-windows-0.17.1', 'zig.exe')
TARGET = 'x86_64-linux-gnu.2.31'
OUT = os.path.join(ROOT, 'out', 'linux')
CACHE = os.path.join(OUT, 'zigcache')


def env():
    e = dict(os.environ)
    e['ZIG_GLOBAL_CACHE_DIR'] = CACHE
    e['ZIG_LOCAL_CACHE_DIR'] = CACHE
    return e


def bat_var(name):
    with open(os.path.join(ROOT, 'build_vulkan.bat')) as f:
        for line in f:
            if line.startswith('set %s=' % name):
                return line[len('set %s=' % name):].split()
    sys.exit('no %s line in build_vulkan.bat' % name)


def sources():
    rep = {'src\\plat\\plat_win32.c': 'src\\plat\\plat_sdl.c', 'src\\render\\vkwin32.c': 'src\\render\\vksdl.c',
           'src\\plat\\platsys_win32.c': 'src\\plat\\platsys_posix.c', 'src\\core\\inpdi.c': 'src\\core\\inpdi_sdl.c',
           'src\\modern\\padspk.c': 'src\\modern\\padspk_sdl.c', 'src\\modern\\vr.c': 'src\\modern\\vr_none.c'}
    drop = {'src\\plat\\platdisp_win32.c', 'src\\render\\d8d3d11.c'}
    src = [rep.get(s, s) for s in bat_var('SRC') if s not in drop]
    # (sndmix.c is in build_vulkan.bat's SRC since 2026-11-17)
    src += ['src\\sound\\sndmix_sdl.c', 'src\\sound\\musmix.c', 'src\\plat\\sha256.c',
            'src\\game\\introvid_sdl.c', 'src\\net\\upnpc.c', 'src\\plat\\pathfold.c',
            'src\\plat\\crash_posix.c']     # (2026-11-17: the crash handler and stall watchdog, linux.md 11)
    return src


def cflags(lua=False):
    inc = ['compat/linux', 'include', 'third_party/lua/src', 'third_party/vulkan/include', 'third_party/volk',
           'third_party/sdl3/include', 'third_party/openxr/sdk/include', 'third_party/dr_libs', 'third_party/stb',
           'third_party/stb_headers', 'third_party/pl_mpeg', 'src/render']
    # -gline-tables-only (was -g0): file / line tables for llvm-symbolizer, so a Deck crash report's frames resolve to
    # source lines here (tools\linux_addr2sym.py); the code is the same
    f = ['cc', '-target', TARGET, '-O2', '-gline-tables-only', '-std=gnu11', '-fno-strict-aliasing', '-D_GNU_SOURCE',
         '-fms-extensions', '-Wno-microsoft-anon-tag', '-Wno-date-time']
    if lua:
        return f + ['-DLUA_USE_LINUX']
    f += ['-DRCRE_PLAT_SDL', '-include', 'msvc.h']
    for i in inc:
        f += ['-I', os.path.join(ROOT, i)]
    return f


def compile_one(src, lua=False):
    name = re.sub(r'[\\/]', '_', os.path.splitext(src)[0]) + '.o'
    obj = os.path.join(OUT, 'game', name)
    p = subprocess.run([ZIG] + cflags(lua) + ['-c', '-o', obj, os.path.join(ROOT, src)], capture_output=True,
                       text=True, cwd=ROOT, env=env())
    warnings = [l for l in p.stderr.splitlines() if 'warning:' in l]
    errors = [l for l in p.stderr.splitlines() if 'error:' in l]
    return src, obj, p.returncode, warnings, errors


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    ap.add_argument('--warnings', action='store_true')
    ap.add_argument('--fresh', action='store_true', help="a new, empty compiler cache (zig's cache hides the warnings of "
                    "unchanged files): every source compiled again, the cache removed after")
    a = ap.parse_args()
    global CACHE
    if a.fresh:
        import shutil
        CACHE = os.path.join(OUT, 'zigcache_fresh')
        shutil.rmtree(CACHE, ignore_errors=True)
        try:
            return build(a)
        finally:
            shutil.rmtree(CACHE, ignore_errors=True)
    return build(a)


def build(a):
    os.makedirs(os.path.join(OUT, 'game'), exist_ok=True)
    gen = os.path.join(OUT, 'gen', 'platres.c')
    subprocess.run([sys.executable, os.path.join(HERE, 'linux_res.py'), gen], check=True, capture_output=True)
    # the build's date and time for the log's "Build date" line (gminit.c): written at every build, so it is
    # compiled again every time (gminit.c's own __DATE__ / __TIME__ came from zig's cache: the first Deck logs said
    # 15:26 for a 19:09 build); the same stamp names the build's symbol map in out\linux\syms
    import time
    stamp = time.localtime()
    bdate = os.path.join(OUT, 'gen', 'builddate.c')
    with open(bdate, 'w', newline='\r\n') as f:
        f.write('/* generated by tools\\build_linux.py at every build */\n')
        f.write('const char g_rcreBuildDate[] = "%s (id %s)";\n' % (time.strftime('%b %d %Y %H:%M:%S', stamp),
                                                                  time.strftime('%Y%m%d-%H%M%S', stamp)))
    jobs = [(s, False) for s in sources()] + [(s, True) for s in bat_var('LUAFILES')] + \
           [(os.path.relpath(gen, ROOT), False), (os.path.relpath(bdate, ROOT), False)]
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        res = list(ex.map(lambda j: compile_one(*j), jobs))
    failed = [r for r in res if r[2] != 0]
    nwarn = sum(len(r[3]) for r in res)
    for r in failed:
        print('FAILED', r[0])
        for l in r[4][:5]:
            print('   ', l)
    if a.warnings:
        for r in res:
            for l in r[3]:
                print(l)
    print('%d sources compiled, %d failed, %d warnings' % (len(res) - len(failed), len(failed), nwarn))
    if failed:
        return 1
    exe = os.path.join(OUT, 'RcCarsRe')
    link = [ZIG, 'cc', '-target', TARGET, '-o', exe] + [r[1] for r in res] + \
           [os.path.join(OUT, 'sdl3', 'libSDL3.so.0'), '-lm', '-ldl', '-lpthread', '-Wl,-rpath,$ORIGIN']
    p = subprocess.run(link, capture_output=True, text=True, cwd=ROOT, env=env())
    if p.returncode:
        undef = sorted(set(re.findall(r"undefined symbol: (\S+)", p.stderr)))
        print('LINK FAILED: %d undefined symbols' % len(undef))
        for u in undef:
            print('   ', u)
        if not undef:
            print(p.stderr[-3000:])
        return 1
    print('linked', exe, os.path.getsize(exe), 'bytes')
    # the symbol map (the crash reports' addresses -> functions, tools\linux_addr2sym.py) and a copy of the ELF with
    # its line tables, both named by the build's stamp, so that a log of an older build still resolves
    import linux_symmap
    sid = time.strftime('%Y%m%d-%H%M%S', stamp)
    n = linux_symmap.write_map(exe, os.path.join(OUT, 'RcCarsRe.map'))
    syms = os.path.join(OUT, 'syms')
    os.makedirs(syms, exist_ok=True)
    import shutil
    shutil.copyfile(os.path.join(OUT, 'RcCarsRe.map'), os.path.join(syms, 'RcCarsRe_%s.map' % sid))
    shutil.copyfile(exe, os.path.join(syms, 'RcCarsRe_%s.elf' % sid))
    kept = sorted(f for f in os.listdir(syms) if f.endswith('.elf'))
    for old in kept[:-10]:          # the last 10 builds are kept
        for ext in ('.elf', '.map'):
            p = os.path.join(syms, old[:-4] + ext)
            if os.path.exists(p):
                os.remove(p)
    print('symbol map', os.path.join(OUT, 'RcCarsRe.map'), n, 'functions; build id', sid)
    return 0


if __name__ == '__main__':
    sys.exit(main())
