#!/usr/bin/env python3
"""Brings this folder to the newest release of the project. The Updates page of the installer window uses it too.

    python scripts/update.py             install the newest release, then finish the games that were built before
    python scripts/update.py --check     only say whether there is one (exit 0: there is; 1: up to date, or no network)
    python scripts/update.py --daily     the check play.sh runs in the background, at most once a day: a notice when there is one

* This copy's version is version.txt. A beta copy is offered betas and releases, any other copy only releases.
* A git checkout moves to the release's tag, forwards only. Nothing is done while it has changes or commits of its own.
* Any other copy gets the release's files: on Windows the zip of the release page (its SHA-256 is checked against the one
  GitHub publishes), elsewhere the source of the tag. Files that did not change are not written. What belongs to you or to
  a build is never written or deleted (PROTECTED). deps/update.json lists the files of the release, so the next update can
  delete what was dropped and keep a copy of a file you edited (deps/update_backup/). version.txt is written last: an
  update that was interrupted is offered again and finishes the rest.
* A built game stays as it is. When the new files change how it is built, the steps to repeat are taken off its list of
  finished ones (state.json); the next build repeats only those.

Python's standard library only.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import ssl
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import games  # noqa: E402

LINUX = sys.platform.startswith('linux')
FOLDER = os.path.dirname(HERE)
PROJECT = 'ShimoeKoharu/KoharuRecompiler'
API = 'https://api.github.com/repos/%s/releases?per_page=30' % PROJECT
RUNTIME = 'deps/tomodachi-runtime-local.zip'              # the one file of deps/ that belongs to a release (Windows)
# never written, never deleted: the first part of the path, lower case; a trailing * is a prefix
PROTECTED = ('.git', 'build', 'build-*', 'dist', 'deps', 'config', 'saves', 'mods', 'userdata*', 'build_location.txt')
LIST, BACKUP = os.path.join('deps', 'update.json'), os.path.join('deps', 'update_backup')
STEPS = ['convert', 'tables', 'lift', 'sdk', 'compile', 'link', 'prepare']       # of setup.py, the ones it can skip
# changed file -> the first step to repeat (the first rule that fits; None: the build does not read it)
RULES = [(RUNTIME, 'compile'), ('scripts/setup.py', 'compile'), ('scripts/shader_store.py', 'prepare'), ('scripts/', None),
         ('runtime/', 'compile'), ('third_party/', 'compile'), ('fighter_sdk/', 'compile'), ('code_mods/', 'link'), ('launcher/', 'link'),
         ('tools/extract/nso2elf.py', 'convert'), ('tools/extract/bntx_png.c', 'link'), ('tools/extract/', None),
         ('tools/lifter/build', 'compile'), ('tools/lifter/compile_main.py', 'compile'), ('tools/lifter/sdklift', 'sdk'), ('tools/lifter/', 'tables'),
         ('tools/nro/', 'sdk')]


class Problem(Exception):
    """What went wrong, in words for the person using it."""


# ------------------------------------------------------------------------------------------------------ versions
def order(version):
    """'v1.0.3-beta.2' -> something that sorts: 1.0.3-beta.2 < 1.0.3-beta.10 < 1.0.3 < 1.1.0-beta.1. None: not a version."""
    m = re.fullmatch(r'v?(\d+(?:\.\d+)*)(?:-beta\.?(\d+)?)?', version.strip())
    if not m:
        return None
    numbers = [int(n) for n in m.group(1).split('.')]
    return tuple((numbers + [0, 0, 0, 0])[:4]), 0 if '-' in version else 1, int(m.group(2) or 0)


def is_beta(version):
    return '-' in version


def current(folder=FOLDER):
    try:
        with open(os.path.join(folder, 'version.txt')) as f:
            return f.read().strip() or '0'
    except OSError:
        return '0'


def spoken(version):
    """'v1.0.3-beta.2' -> '1.0.3 beta 2'"""
    return version.lstrip('v').replace('-beta.', ' beta ').replace('-', ' ')


class Release:
    def __init__(self, d):
        self.tag, self.notes, self.date = d['tag_name'], (d.get('body') or '').replace('\r', ''), (d.get('published_at') or '')[:10]
        self.name = spoken(self.tag)
        a = next((a for a in d.get('assets', []) if re.search(r'-Windows-.*\.zip$', a['name'])), None)
        self.zip = a and (a['browser_download_url'], a['size'], (a.get('digest') or '').replace('sha256:', ''))

    def what_changed(self):
        """The notes as plain text, without the part on how to install."""
        s = re.split(r'\n\*\*(?:Updating|Linux|Windows)\b', self.notes)[0]
        s = re.sub(r'\[([^\]]*)\]\([^)]*\)', r'\1', s)
        return re.sub(r'\*\*|`|^#+ *', '', re.sub(r'(?m)^[-*] ', '•  ', s), flags=re.M).strip()


def newest(mine, releases):
    """The release to offer, or None. mine: this copy's version."""
    me = order(mine) or order('0')
    good = [r for r in releases if order(r.tag) and order(r.tag) > me and (is_beta(mine) or not is_beta(r.tag))]
    return max(good, key=lambda r: order(r.tag), default=None)


# ------------------------------------------------------------------------------------------------------ http
def get(url, part=None, timeout=60):
    """The bytes of an address. part(done): called while they come in."""
    agent = {'User-Agent': 'KoharuRecompiler'}
    try:
        with urllib.request.urlopen(urllib.request.Request(url, headers=agent), timeout=timeout) as r:
            data = bytearray()
            while True:
                b = r.read(1 << 18)
                if not b:
                    return bytes(data)
                data += b
                if part:
                    part(len(data))
    except urllib.error.HTTPError as e:
        raise Problem('GitHub asks to wait. Try again in an hour.' if e.code in (403, 429) else 'GitHub answered with error %d. Try again later.' % e.code)
    except OSError as e:
        reason = getattr(e, 'reason', e)
        if not (isinstance(reason, ssl.SSLError) or 'CERTIFICATE_VERIFY_FAILED' in str(e)):
            raise Problem('GitHub could not be reached. Check your internet connection.')
    # Python's certificate check failed (a root certificate Windows had not fetched yet): the system's curl checks with the system
    curl = os.path.join(os.environ.get('SystemRoot', r'C:\Windows'), 'System32', 'curl.exe')
    curl = curl if os.path.isfile(curl) else shutil.which('curl')
    r = curl and subprocess.run([curl, '-L', '--fail', '--silent', '--max-time', '600', '-A', agent['User-Agent'], url], capture_output=True)
    if not r or r.returncode:
        raise Problem('The connection to GitHub could not be checked. Is the date of this PC right?')
    return r.stdout


def look(version=None):
    """The release to offer to this copy, or None."""
    try:
        found = [Release(d) for d in json.loads(get(API).decode('utf-8')) if not d.get('draft')]
    except (ValueError, KeyError, TypeError):
        raise Problem('GitHub\'s answer could not be read. Try again later.')
    return newest(version or current(), found)


# ------------------------------------------------------------------------------------------------------ a git checkout
def git(folder, *args):
    return subprocess.run(['git', '-C', folder] + list(args), capture_output=True, text=True, encoding='utf-8', errors='replace', stdin=subprocess.DEVNULL,
                          env=dict(os.environ, GIT_TERMINAL_PROMPT='0'), creationflags=0 if os.name != 'nt' else 0x08000000)


def is_git(folder=FOLDER):
    return os.path.exists(os.path.join(folder, '.git')) and bool(shutil.which('git'))


def by_git(tag, folder, source=None, before=lambda names: None):
    """-> the files that changed"""
    if git(folder, 'status', '--porcelain', '--untracked-files=no').stdout.strip():
        raise Problem('You changed files of this project yourself. Put them back or commit them first (git status shows them).')
    if git(folder, 'fetch', '-q', source or 'https://github.com/%s.git' % PROJECT, 'refs/tags/%s:refs/tags/%s' % (tag, tag)).returncode:
        raise Problem('The new version could not be fetched with git. Check your internet connection.')
    old = git(folder, 'rev-parse', 'HEAD').stdout.strip()
    if git(folder, 'merge-base', '--is-ancestor', 'HEAD', tag).returncode:
        raise Problem('This folder has commits of its own, so it is not updated by itself. Use git to merge %s.' % tag)
    names = [n for n in git(folder, 'diff', '--name-only', '-z', old, tag).stdout.split('\0') if n]
    before(names)
    on_branch = git(folder, 'symbolic-ref', '-q', 'HEAD').returncode == 0
    r = git(folder, 'merge', '-q', '--ff-only', tag) if on_branch else git(folder, 'checkout', '-q', tag)
    if r.returncode:
        raise Problem('Git could not switch to %s: %s' % (tag, (r.stderr or r.stdout).strip()[:300]))
    return names


# ------------------------------------------------------------------------------------------------------ any other copy
def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def protected(rel):
    first = rel.split('/')[0].lower()
    return rel != RUNTIME and any(first.startswith(p[:-1]) if p.endswith('*') else first == p for p in PROTECTED)


def unpack(data, to):
    """The release's files in an empty folder -> {path in the project: (file, may it be run)}"""
    path = os.path.join(to, 'release.zip')
    with open(path, 'wb') as f:
        f.write(data)
    files = {}
    try:
        with zipfile.ZipFile(path) as z:
            for i in z.infolist():
                if i.is_dir():
                    continue
                parts = i.filename.split('/')
                rel = '/'.join(parts[1:])
                if not rel or ':' in rel or '\\' in rel or any(p in ('', '.', '..') for p in parts):
                    raise Problem('The download holds a path that is not allowed (%s). Nothing was changed.' % i.filename)
                files[rel] = os.path.join(to, '%06d' % len(files)), bool(i.external_attr >> 16 & 0o111)
                with z.open(i) as src, open(files[rel][0], 'wb') as dst:
                    shutil.copyfileobj(src, dst)
    except (zipfile.BadZipFile, EOFError, OSError):
        raise Problem('The download is damaged. Nothing was changed. Try again.')
    if 'scripts/setup.py' not in files or 'version.txt' not in files:
        raise Problem('The download does not look like this project. Nothing was changed.')
    return files


def put(files, folder, before=lambda names: None):
    """Writes the release's files over this copy's -> the ones that changed. before(names): called with them before the first
    one is written, so that an update that breaks off leaves no build that looks finished."""
    try:
        with open(os.path.join(folder, LIST), encoding='utf-8') as f:
            old = json.load(f)['files']
    except (OSError, ValueError, KeyError):
        old = {}
    here = lambda rel: os.path.join(folder, *rel.split('/'))
    keep = lambda rel: os.path.join(folder, BACKUP, time.strftime('%Y%m%d_%H%M%S'), *rel.split('/'))
    new = {rel: sha256(p) for rel, (p, _) in files.items() if not protected(rel)}
    try:
        have = {rel: sha256(here(rel)) for rel in new if os.path.isfile(here(rel))}
        write = sorted(rel for rel in new if have.get(rel) != new[rel] and rel != 'version.txt')
        drop = sorted(rel for rel in set(old) - set(new) if not protected(rel) and '..' not in rel.split('/') and
                      os.path.isfile(here(rel)) and sha256(here(rel)) == old[rel])
        before(write + drop)
        for rel in write:
            dst = here(rel)
            if rel in have and old.get(rel, have[rel]) != have[rel]:         # edited by you: a copy stays
                os.makedirs(os.path.dirname(keep(rel)), exist_ok=True)
                shutil.copy2(dst, keep(rel))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(files[rel][0], dst + '.new')
            if files[rel][1]:
                os.chmod(dst + '.new', 0o755)
            os.replace(dst + '.new', dst)
        for rel in drop:
            os.remove(here(rel))
        write_list(new, folder)
        return write + drop
    except OSError as e:
        raise Problem('A file could not be written (%s). Close the game and everything else that uses this folder, then update again.' % e)


def write_list(files, folder):
    os.makedirs(os.path.join(folder, 'deps'), exist_ok=True)
    with open(os.path.join(folder, LIST), 'w', encoding='utf-8') as f:
        json.dump({'files': files}, f, indent=0, sort_keys=True)


def by_zip(rel, folder, say, windows):
    if windows:
        if not rel.zip or len(rel.zip[2]) != 64:
            raise Problem('Version %s has no Windows download yet. Try again later.' % rel.name)
        url, size, digest = rel.zip
    else:
        url, size, digest = 'https://codeload.github.com/%s/zip/refs/tags/%s' % (PROJECT, rel.tag), 0, None
    say('Downloading version %s' % rel.name)
    data = get(url, lambda n: say('Downloading version %s: %.1f%s MB' % (rel.name, n / 1e6, ' of %.1f' % (size / 1e6) if size else '')), 120)
    if digest and hashlib.sha256(data).hexdigest() != digest:
        raise Problem('The download is not the file the project published. Nothing was changed. Try again.')
    say('Installing version %s' % rel.name)
    with tempfile.TemporaryDirectory(prefix='koharu_update_') as tmp:
        files = unpack(data, tmp)
        changed = put(files, folder, mark_builds)
        shutil.copyfile(files['version.txt'][0], os.path.join(folder, 'version.txt'))
    return changed


# ------------------------------------------------------------------------------------------------------ the built games
def first_step(names):
    """The first build step that reads one of these files, or None."""
    found = []
    for n in names:
        found += [step for start, step in RULES if n.startswith(start)][:1]
    return min((s for s in found if s), key=STEPS.index, default=None)


def state(g):
    try:
        with open(os.path.join(g.build_dir(LINUX), 'state.json'), encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def unfinished(g):
    """A game that was built once, with steps to repeat."""
    done = state(g).get('done', {})
    return bool(done) and any(s not in done for s in STEPS) and os.path.isdir(os.path.join(g.build_dir(LINUX), 'work'))


def dump_of(g):
    """The unpacked game files the last build was made from, or ''."""
    d = os.path.dirname(state(g).get('dump', {}).get('romfs') or '')
    return d if d and all(os.path.isdir(os.path.join(d, n)) for n in ('exefs', 'romfs')) else ''


def mark_builds(names):
    step = first_step(names)
    for g in games.GAMES if step else ():
        st = state(g)
        if st.get('done'):
            for s in STEPS[STEPS.index(step):]:
                st['done'].pop(s, None)
            path = os.path.join(g.build_dir(LINUX), 'state.json')
            with open(path + '.new', 'w', encoding='utf-8') as f:
                json.dump(st, f, indent=1)
            os.replace(path + '.new', path)


def install(rel, say=print, folder=FOLDER, windows=not LINUX):
    """Brings this copy to a release. Raises Problem; a copy that could not be updated stays usable."""
    if is_git(folder):
        say('Installing version %s' % rel.name)
        return by_git(rel.tag, folder, before=mark_builds)
    return by_zip(rel, folder, say, windows)


# ------------------------------------------------------------------------------------------------------ without the window
def notice(rel):
    """Linux: what play.sh's daily look leaves for the person playing."""
    path = os.path.join(games.get(games.DEFAULT).data_dir(), 'update_available')
    if not rel:
        if os.path.exists(path):
            os.remove(path)
        return
    text = 'Version %s is out (you have %s). Open KoharuRecompiler and go to Updates.' % (rel.name, spoken(current()))
    with open(path, 'w') as f:
        f.write(text + '\n')
    if shutil.which('notify-send'):
        subprocess.run(['notify-send', 'KoharuRecompiler', text], check=False)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--check', action='store_true', help='only say whether there is a newer version')
    ap.add_argument('--daily', action='store_true', help='the same in the background, at most once a day')
    a = ap.parse_args()
    if a.daily:
        stamp = os.path.join(games.get(games.DEFAULT).data_dir(), 'update_checked')
        if os.path.exists(stamp) and time.time() - os.path.getmtime(stamp) < 86400:
            return 0
        os.makedirs(os.path.dirname(stamp), exist_ok=True)
        with open(stamp, 'w'):
            pass
    try:
        rel = look()
        if a.daily:
            notice(rel)
            return 0
        if a.check:
            print('version %s is out (this copy: %s)' % (rel.name, spoken(current())) if rel else 'up to date (%s)' % spoken(current()))
            return 0 if rel else 1
        if rel:
            install(rel)
            print('updated to %s' % rel.name)
            notice(None)
        else:
            print('up to date (%s)' % spoken(current()))
    except Problem as e:
        print('update: %s' % e, file=sys.stderr)
        return 1
    import installer_core as core
    for g in games.GAMES:
        if unfinished(g) and dump_of(g):
            print('finishing %s' % g.name, flush=True)
            cmd, env = core.finish_command(g)
            if subprocess.run(cmd, env=dict(os.environ, **env)).returncode:
                return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
