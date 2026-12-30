"""Builds the game from the user's own disc image: run by MonsterHouseRecomp.exe (host.c) with
the Python and the compiler that it carries.

They come with the project's own code, compiled, and none of the game's: that is taken from
the disc image here, translated to C and compiled, on the user's computer. Prints
"progress <0 to 1> <what>" as it goes, and the reason last when it fails.
"""
import argparse
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys

APP = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(APP)
ZIG = os.path.join(TOOLS, 'zig', 'zig.exe' if os.name == 'nt' else 'zig')
QUIET = {'creationflags': 0x08000000} if os.name == 'nt' else {}   # no console window for each
DISC_ID, DOL_SHA1 = 'GK5E78', 'e797db48d2e76550029a855d2bf4e5ae70c61b52'
C_FLAGS = ['-O2', '-g0', '-DNDEBUG', '-std=gnu11', '-fno-strict-aliasing', '-fwrapv', '-ffp-contract=off', '-w']
LIBS = ('winmm setupapi dinput8 opengl32 dbghelp ws2_32 version imm32 ole32 oleaut32 gdi32 user32 '
        'shell32 advapi32 kernel32 winspool uuid comdlg32').split()


class Stop(Exception):
    pass


def progress(at, what):
    print('progress %.3f %s' % (at, what), flush=True)


def run(command, **kw):
    return subprocess.run(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          encoding='utf-8', errors='replace', **QUIET, **kw)


def python(script, *args):
    r = run([sys.executable, '-E', '-s', os.path.join(APP, 'recomp', script), *args])
    if r.returncode:
        raise Stop(r.stdout.strip()[-1500:])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--game', required=True)
    ap.add_argument('--data', required=True)
    ap.add_argument('--version', required=True)
    a = ap.parse_args()
    work, out = os.path.join(a.data, 'build', 'work'), os.path.join(a.data, 'game')
    gen, objects, cache = (os.path.join(work, d) for d in ('gen', 'obj', 'cache'))
    os.makedirs(work, exist_ok=True)
    if shutil.disk_usage(a.data).free < 3 << 30:
        raise Stop('This needs 3 GB of free disk space.')
    env = dict(os.environ, ZIG_GLOBAL_CACHE_DIR=cache, ZIG_LOCAL_CACHE_DIR=cache)

    def zig(*args):
        r = run([ZIG, *args], env=env, cwd=work)
        if r.returncode:
            raise Stop('The compiler stopped:\n' + r.stdout.strip()[-3000:])

    progress(0.10, 'Checking your disc image')
    dol = os.path.join(work, 'main.dol')
    python('extract_dol.py', a.game, dol, DISC_ID, DOL_SHA1)

    # What an earlier run finished is used again, if it was this version's.
    stamp = os.path.join(gen, 'version')
    if not (os.path.exists(stamp) and open(stamp).read() == a.version):
        progress(0.12, "Translating the game's code")
        shutil.rmtree(gen, ignore_errors=True)
        shutil.rmtree(objects, ignore_errors=True)
        python('recomp.py', dol, os.path.join(APP, 'symbols.txt'), gen, os.path.join(APP, 'tables'))
        with open(stamp, 'w') as f:
            f.write(a.version)
    os.makedirs(objects, exist_ok=True)

    with open(os.path.join(gen, 'sources.cmake')) as f:
        names = sorted(set(re.findall(r'(\w+\.c)\b', f.read())))

    def compile_one(name):
        obj = os.path.join(objects, name[:-2] + '.obj')
        if not os.path.exists(obj):
            zig('cc', '-target', 'x86_64-windows-gnu', *C_FLAGS, '-I', os.path.join(APP, 'include'), '-I', gen,
                '-c', os.path.join(gen, name), '-o', obj + '.part')
            os.replace(obj + '.part', obj)   # so that one cut short is not taken for done
        return obj

    progress(0.15, 'Compiling the game')
    with concurrent.futures.ThreadPoolExecutor(max(1, min(16, (os.cpu_count() or 2) - 1))) as pool:
        jobs = [pool.submit(compile_one, n) for n in names]
        try:
            for done, job in enumerate(concurrent.futures.as_completed(jobs), 1):
                job.result()
                progress(0.15 + 0.60 * done / len(jobs), 'Compiling the game (%d of %d)' % (done, len(jobs)))
        except BaseException:
            pool.shutdown(wait=False, cancel_futures=True)
            raise

    progress(0.76, 'Putting it together: a few minutes more')
    exe = os.path.join(work, 'monsterhouse.exe')
    with open(os.path.join(work, 'link.rsp'), 'w', encoding='utf-8') as f:
        lib = os.path.join(APP, 'lib').replace('\\', '/')
        f.write('-Wl,--whole-archive\n"%s/runtime.a"\n-Wl,--no-whole-archive\n' % lib)
        f.writelines('"%s"\n' % j.result().replace('\\', '/') for j in jobs)
        f.write('"%s/libSDL2.a"\n' % lib)
        f.writelines('-l%s\n' % x for x in LIBS)
    zig('c++', '-target', 'x86_64-windows-gnu', '-O2', '-static', '-s', '@link.rsp', '-o', exe)

    # The game reads its disc as it is played, so it keeps the image too.
    with open(a.game, 'rb') as f:
        kind = '.ciso' if f.read(4) == b'CISO' else '.iso'
    rom = os.path.join(a.data, 'rom', 'monsterhouse' + kind)
    os.makedirs(os.path.dirname(rom), exist_ok=True)
    if not os.path.exists(rom):
        progress(0.96, 'Keeping a copy of the disc image')
        try:
            os.link(a.game, rom)   # the same file under a second name: no space, no wait
        except OSError:
            shutil.copyfile(a.game, rom + '.part')
            os.replace(rom + '.part', rom)
    os.makedirs(out, exist_ok=True)
    version = os.path.join(out, 'version.txt')
    if os.path.exists(version):
        os.remove(version)
    shutil.copyfile(exe, os.path.join(out, 'monsterhouse.exe'))
    with open(version, 'w') as f:      # last: with it, the build is whole
        f.write(a.version)


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    try:
        main()
    except Stop as e:
        print(e, flush=True)
        sys.exit(1)
    except OSError as e:
        print('Windows did not allow that: %s' % e, flush=True)
        sys.exit(1)
