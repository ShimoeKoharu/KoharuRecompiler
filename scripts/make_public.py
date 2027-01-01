#!/usr/bin/env python3
"""The public Windows download, made on Linux: the project's files and the Windows programs built from them, in one zip. The player unpacks
it, opens KoharuRecompiler.cmd and picks their own game file; nothing of the game is in it.

    python scripts/make_public.py --mingw <llvm-mingw> --glslang-src <glslang 16.6.0> --sdl3 <SDL3 VC package> --ffmpeg <FFmpeg with include/>
                                  [--opus <folder of libopus-0.dll and its COPYING>] [--out dist]

1. the files git tracks or would track (never an ignored one: builds, dumps, downloads) are copied to a temporary folder
2. scripts/make_release.py runs in that copy and makes the runtime package, with its audit
3. the package goes into the copy's deps/, where scripts/install.py finds it, and everything into KoharuRecompiler-Windows-<version>.zip, which
   is looked through once more: no game file, no key, no path or name of this PC"""
import argparse
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME = 'KoharuRecompiler'
# what a Switch game, a dump or a build consists of: none of it may be in the download
GAME_FILE = re.compile(r'(?i)\.(xci|nsp|nsz|xcz|nca|nro|nso|keys|bntx|bfres|sarc|zs|bars|bwav|sav|elf|so|obj|pdb)$|(^|/)(main\.npdm|prod\.keys|title\.keys)$')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for n in ('mingw', 'glslang-src', 'sdl3', 'ffmpeg'):
        ap.add_argument('--' + n, required=True)
    ap.add_argument('--opus'), ap.add_argument('--out', default=os.path.join(REPO, 'dist'))
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='koharu_') as tmp:      # outside the project: make_release.py must not take its git state for the copy's
        make(a, out, tmp)


def make(a, out, tmp):
    top = os.path.join(tmp, 'public', NAME)
    files = subprocess.run(['git', '-C', REPO, 'ls-files', '-co', '--exclude-standard', '-z'], capture_output=True, check=True).stdout.decode().split('\0')
    files = sorted(f for f in files if f and os.path.isfile(os.path.join(REPO, f)) and not f.startswith('docs/superpowers/'))
    for f in files:
        os.makedirs(os.path.dirname(os.path.join(top, f)), exist_ok=True)
        shutil.copy2(os.path.join(REPO, f), os.path.join(top, f))
    with open(os.path.join(top, NAME + '.cmd'), 'rb') as f:      # cmd.exe wants CR LF
        text = f.read().replace(b'\r\n', b'\n').replace(b'\n', b'\r\n')
    with open(os.path.join(top, NAME + '.cmd'), 'wb') as f:
        f.write(text)
    print('%d files copied' % len(files), flush=True)

    deps = os.path.join(REPO, 'deps')
    argv = [sys.executable, os.path.join(top, 'scripts', 'make_release.py'), '--mingw', a.mingw, '--glslang-src', a.glslang_src, '--sdl3', a.sdl3, '--build', os.path.join(tmp, 'build'), '--out',
            os.path.join(top, 'deps'), '--vulkan-headers', os.path.join(deps, 'Vulkan-Headers'), '--suyu', os.path.join(deps, 'suyu'), '--imgui', os.path.join(deps, 'imgui')]
    if a.opus:
        d = os.path.join(tmp, 'opus')
        os.makedirs(d, exist_ok=True)
        shutil.copyfile(os.path.join(a.opus, 'bin', 'libopus-0.dll'), os.path.join(d, 'opus.dll'))
        shutil.copyfile(os.path.join(a.opus, 'share', 'licenses', 'opus', 'COPYING'), os.path.join(d, 'LICENSE-opus.txt'))
        argv += ['--opus', os.path.join(d, 'opus.dll')]
    if subprocess.run(argv, env=dict(os.environ, FFMPEG_ROOT=os.path.abspath(a.ffmpeg), PYTHONDONTWRITEBYTECODE='1')).returncode:
        sys.exit('the runtime package was not made')

    spec = importlib.util.spec_from_file_location('make_release', os.path.join(REPO, 'scripts', 'make_release.py'))
    rel = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(rel)
    personal = [re.compile(p) for p in rel.personal_patterns()]
    public = b'ShimoeKoharu/KoharuRecompiler'          # this project's address: the maintainer's GitHub name is meant to be read there
    bad, names = [], []
    for root, dirs, fs in os.walk(top):
        dirs[:] = [d for d in dirs if d != '__pycache__']
        names += [os.path.relpath(os.path.join(root, f), top).replace(os.sep, '/') for f in fs]
    for n in sorted(names):
        if GAME_FILE.search(n):
            bad.append('%s: a kind of file that must not be in the download' % n)
        if not n.startswith('deps/'):             # (the package in deps/ went through make_release.py's audit)
            data = open(os.path.join(top, n), 'rb').read()
            data = data.replace(public, b'')
            data = re.sub(rb'C:\\+Users\\+x\\', b'', data)          # the made-up user "x" in a comment of build.py
            bad += ['%s: a path or name of this PC (%r)' % (n, m.group(0)[:60]) for m in (rx.search(data) for rx in personal) if m]
    if bad:
        sys.exit('NOT written:\n  ' + '\n  '.join(bad))
    ver = open(os.path.join(REPO, 'version.txt')).read().strip()
    z = os.path.join(out, '%s-Windows-%s.zip' % (NAME, ver))
    with zipfile.ZipFile(z, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as f:
        for n in sorted(names):
            f.write(os.path.join(top, n), NAME + '/' + n)
    print('\n%s: %d files, %.1f MB, sha256 %s' % (z, len(names), os.path.getsize(z) / 1048576, rel.sha256(z)))


if __name__ == '__main__':
    main()
