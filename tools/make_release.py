#!/usr/bin/env python3
"""tools/make_release.py [version] : the package for people who want to play, as
dist/MonsterHouseRecomp-v<version>-Windows-x64.zip. From Linux or WSL, after the toolkit has
been patched (any configure does it), with `pip install ziglang==0.17.1`. It needs no disc image,
and nothing of the game goes into the package: see setup/ for what happens on the user's side.
"""
import concurrent.futures
import glob
import os
import shutil
import subprocess
import sys
import tarfile
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TK = os.path.join(ROOT, 'gcn-recomp')
RT = os.path.join(TK, 'runtime')
TMP = os.path.join(ROOT, 'build-release')
ZIG_VERSION, SDL = '0.17.1', '2.30.9'
PYTHON = ('https://github.com/astral-sh/python-build-standalone/releases/download/20261215/'
          'cpython-3.12.16%2B20261215-x86_64-pc-windows-msvc-install_only_stripped.tar.gz')
SDL_URL = f'https://github.com/libsdl-org/SDL/releases/download/release-{SDL}/SDL2-devel-{SDL}-mingw.tar.gz'
TARGET = ['-target', 'x86_64-windows-gnu']
FLAGS = ['-O2', '-g0', '-DNDEBUG', '-w', '-DGCN_APP_LABEL="Monster House Recomp"', '-DGCN_DEFAULT_ISO=""',
         '-DGCN_DISC_ID="GK5E78"', '-DGCN_GAME_FPS=60', '-DGCN_GAME_TITLE="Monster House"']


def zig(*args):
    # Objects keep the name of the temporary file they were made as, so that is a neutral one.
    cache = '/tmp/zig-cache'
    subprocess.run([sys.executable, '-m', 'ziglang', *args], check=True,
                   env=dict(os.environ, ZIG_GLOBAL_CACHE_DIR=cache, ZIG_LOCAL_CACHE_DIR=cache))


def fetch(url, name):
    path = os.path.join(TMP, name)
    if not os.path.exists(path):
        print('fetching', name)
        urllib.request.urlretrieve(url, path + '.part')
        os.replace(path + '.part', path)
    return path


def pack(folder, archive):
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for d, _, files in sorted(os.walk(folder)):
            for f in sorted(files):
                p = os.path.join(d, f)
                z.write(p, os.path.relpath(p, folder))


def main():
    version = (sys.argv[1] if len(sys.argv) > 1 else '0.0.0').lstrip('v')
    if not os.path.exists(os.path.join(RT, 'menu.cpp')):
        sys.exit('gcn-recomp has not been patched yet: git -C gcn-recomp apply ../patches/gcn-recomp.patch')
    os.makedirs(os.path.join(TMP, 'obj'), exist_ok=True)

    sdl = os.path.join(TMP, f'SDL2-{SDL}', 'x86_64-w64-mingw32')
    if not os.path.exists(sdl):
        tarfile.open(fetch(SDL_URL, 'sdl.tgz')).extractall(TMP)

    # The runtime and this game's additions, compiled.
    sources = [s for s in glob.glob(RT + '/**/*.cpp', recursive=True)
               if os.path.relpath(s, RT).replace(os.sep, '/') not in ('bench_main.cpp', 'audio_stub.cpp', 'gx/render_stub.cpp')]
    sources += [os.path.join(RT, 'gx', 'glad', 'src', 'gl.c'), *sorted(glob.glob(os.path.join(ROOT, 'src', '*.cpp')))]
    include = ['-I' + RT, '-I' + os.path.join(RT, 'gx', 'glad', 'include'), '-I' + os.path.join(sdl, 'include'),
               '-I' + os.path.join(sdl, 'include', 'SDL2')]

    def build(s):
        obj = os.path.join(TMP, 'obj', os.path.relpath(s, ROOT).replace(os.sep, '_') + '.obj')
        c = s.endswith('.c')
        # No __FILE__ may tell where this was built.
        zig('cc' if c else 'c++', *TARGET, *FLAGS, '-std=gnu11' if c else '-std=gnu++20', *include,
            '-ffile-prefix-map=%s=.' % ROOT, '-c', s, '-o', obj)
        return obj

    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        objects = list(pool.map(build, sorted(sources)))
    print(len(objects), 'files compiled')

    out = os.path.join(TMP, 'tools')     # what goes inside the program
    shutil.rmtree(out, ignore_errors=True)
    app = os.path.join(out, 'app')
    for d in ('lib', 'include', 'recomp', 'tables'):
        os.makedirs(os.path.join(app, d))
    zig('ar', 'qc', os.path.join(app, 'lib', 'runtime.a'), *objects)
    zig('ranlib', os.path.join(app, 'lib', 'runtime.a'))
    shutil.copy(os.path.join(sdl, 'lib', 'libSDL2.a'), os.path.join(app, 'lib'))
    for h in glob.glob(RT + '/**/*.h', recursive=True):   # what the translated code includes
        rel = os.path.relpath(h, RT)
        if not rel.startswith('gx' + os.sep + 'glad'):
            os.makedirs(os.path.dirname(os.path.join(app, 'include', rel)), exist_ok=True)
            shutil.copy(h, os.path.join(app, 'include', rel))
    for p in glob.glob(TK + '/recomp/*.py'):
        shutil.copy(p, os.path.join(app, 'recomp'))
    for t in glob.glob(ROOT + '/recomp/*.txt'):
        shutil.copy(t, os.path.join(app, 'tables'))
    shutil.copy(os.path.join(ROOT, 'analysis', 'symbols.txt'), app)
    shutil.copy(os.path.join(ROOT, 'setup', 'build.py'), app)

    # Python, without what this does not use.
    tarfile.open(fetch(PYTHON, 'python.tgz')).extractall(out)
    py = os.path.join(out, 'python')
    for d in ('tcl', 'include', 'libs', 'Scripts', 'Lib/test', 'Lib/idlelib', 'Lib/tkinter', 'Lib/turtledemo',
              'Lib/ensurepip', 'Lib/site-packages', 'Lib/lib2to3', 'Lib/pydoc_data'):
        shutil.rmtree(os.path.join(py, d), ignore_errors=True)
    for f in glob.glob(py + '/DLLs/*'):
        if os.path.basename(f).lower().startswith(('tcl', 'tk', '_tkinter', '_test')):
            os.remove(f)

    # The Zig compiler.
    subprocess.run([sys.executable, '-m', 'pip', 'download', '-q', 'ziglang==' + ZIG_VERSION, '--platform', 'win_amd64',
                    '--only-binary=:all:', '--no-deps', '-d', TMP], check=True)
    with zipfile.ZipFile(glob.glob(TMP + '/ziglang-*win_amd64.whl')[0]) as z:
        z.extractall(os.path.join(TMP, 'zig'))
    shutil.move(os.path.join(TMP, 'zig', 'ziglang'), os.path.join(out, 'zig'))
    shutil.rmtree(os.path.join(TMP, 'zig'))
    # Its parts for other systems are most of its files, and slow to unzip.
    libc = os.path.join(out, 'zig', 'lib', 'libc')
    for d in os.listdir(libc):
        if d not in ('include', 'mingw'):
            shutil.rmtree(os.path.join(libc, d))
    for d in os.listdir(os.path.join(libc, 'include')):
        if 'windows' not in d and 'mingw' not in d:
            shutil.rmtree(os.path.join(libc, 'include', d))

    # The program, with all of that as a zip at its end, then the zip's size and a mark.
    exe = os.path.join(TMP, 'MonsterHouseRecomp.exe')
    here = os.path.join(ROOT, 'setup')
    numbers = version.split('-')[0].replace('.', ',') + ',0'
    with open(os.path.join(TMP, 'version.h'), 'w') as f:
        f.write('#define VERSION "%s"\n#define VERSION_NUMBERS %s\n' % (version, numbers))
    res = os.path.join(TMP, 'host.res')
    zig('rc', '/i', TMP, '--', os.path.join(here, 'host.rc'), res)
    zig('cc', *TARGET, '-municode', '-O2', '-g0', '-std=gnu11', '-Wall', '-I', TMP, '-ffile-prefix-map=%s=.' % ROOT,
        *(os.path.join(here, f) for f in ('host.c', 'miniz/miniz.c')), res, '-Wl,--subsystem,windows', '-s',
        '-lcomctl32', '-lcomdlg32', '-lshell32', '-lgdi32', '-luser32', '-o', exe)
    payload = os.path.join(TMP, 'tools.zip')
    pack(out, payload)
    with open(exe, 'ab') as f:
        with open(payload, 'rb') as z:
            shutil.copyfileobj(z, f)
        f.write(os.path.getsize(payload).to_bytes(8, 'little') + b'MHRTOOLS')

    package = os.path.join(TMP, 'package')
    shutil.rmtree(package, ignore_errors=True)
    licenses = os.path.join(package, 'licenses')
    os.makedirs(licenses)
    shutil.copy(exe, package)
    shutil.copy(os.path.join(ROOT, 'recomplauncher.json'), package)
    with open(os.path.join(here, 'README.txt')) as r, open(os.path.join(package, 'README.txt'), 'w', newline='\r\n') as w:
        w.write(r.read())
    shutil.copy(os.path.join(ROOT, 'LICENSE'), os.path.join(licenses, 'MonsterHouseRecomp.txt'))
    shutil.copy(os.path.join(ROOT, 'THIRD_PARTY.md'), os.path.join(licenses, 'gcn-recomp and DejaVu.txt'))
    shutil.copy(os.path.join(TMP, f'SDL2-{SDL}', 'LICENSE.txt'), os.path.join(licenses, 'SDL2.txt'))
    shutil.copy(os.path.join(py, 'LICENSE.txt'), os.path.join(licenses, 'Python.txt'))
    shutil.copy(os.path.join(out, 'zig', 'LICENSE'), os.path.join(licenses, 'Zig.txt'))
    shutil.copy(os.path.join(here, 'miniz', 'LICENSE'), os.path.join(licenses, 'miniz.txt'))

    os.makedirs(os.path.join(ROOT, 'dist'), exist_ok=True)
    archive = os.path.join(ROOT, 'dist', 'MonsterHouseRecomp-v%s-Windows-x64.zip' % version)
    pack(package, archive)
    print(archive, os.path.getsize(archive) >> 20, 'MB')


if __name__ == '__main__':
    main()
