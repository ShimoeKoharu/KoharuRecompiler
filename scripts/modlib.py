#!/usr/bin/env python3
"""The player's mods: what the Mods screen of KoharuRecompiler does, without the window.

    python scripts/modlib.py [--json] list | add <file or folder> | on <mod> | off <mod> | up <mod> | down <mod> | remove <mod> | refresh |
                             island <mod> [<item>] [--as <resident to replace>]

A mod is a folder in <build>/mods. What it is follows from what is in it:
    files     a romfs folder: its files lie over the game's
    code      plugin.so / plugin.dll
    parts     new Mii parts (folders with part.json, as the Mii part packs have them)
    island    shared Miis and creations (.ltd*, ShareMii's files) and pictures: they go into the save (islandsave.py), not over the game
mods.txt holds the order and what is on (nnfs.c reads it: mods_names). Tables several mods change (Mii parts, icons, file sizes)
are put together in mods/.merged, made again by refresh() after every change."""
import filecmp
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
if HERE not in sys.path:
    sys.path.insert(0, HERE)
LINUX = sys.platform.startswith('linux')
PLUGIN = 'plugin.so' if LINUX else 'plugin.dll'
LIST, MERGED, MADE = 'mods.txt', '.merged', 'made_for_pc.json'
SHARE = ('.ltd', '.ltdf', '.ltdc', '.ltdg', '.ltdi', '.ltde', '.ltdo', '.ltdl')
MAX_UNPACKED = 4 << 30
MERGE_FORMAT = 1                                          # raise when merge() makes something else from the same mods
# mods that replace the game's program and are made again here as code mods: SHA-256 of their exefs/main -> (code_mods folder, files the
# game never read, where they lay in the mod: left out. An older version of this program moved them to where the game does read them)
REMADE = {'0d54534a41c3bfb48a41379c6b1982251960116e7b91237d7da32b5e3f1e7f80':
          ('size_by_height', {'Main.camera__MiiTouchCameraParam.bgyml': 'MiiTouchCameraParam/Main.camera__MiiTouchCameraParam.bgyml'})}
PARTS_TABLE = 'RSDB/MiiParts.Product.100.rstbl.byml.zs'
PARTS_ORDER = 'Mii/PartsOrder/%s.mii__PartsOrder.bgyml'
ICONS = 'Tex/Pack/MiiEditorIcon.bntx.zs'
SIZES = 'System/Resource/ResourceSizeTable.Product.100.Nin_NX_NVN.rsizetable.zs'
SOLID = ('Beard', 'Ear', 'Faceline', 'Glass', 'Nose')     # kinds of part that are one model


class ModError(Exception):
    """What is wrong, in words for the player."""


def build_dir():
    import installer_core
    return installer_core.build_dir()


def game_romfs(build):
    with open(os.path.join(build, 'state.json'), encoding='utf-8') as f:
        romfs = json.load(f)['dump']['romfs']
    if not os.path.isdir(romfs) and os.path.isdir(os.path.join(build, 'dump', 'romfs')):
        romfs = os.path.join(build, 'dump', 'romfs')      # (the folder was moved: run.py)
    if not os.path.isdir(romfs):
        raise ModError('The game\'s unpacked files are missing. Build the game first.')
    return romfs


def find(folder, name, depth=4):
    """Folders of that name within `depth` levels"""
    out = []
    for here, dirs, _ in os.walk(folder):
        level = 0 if here == folder else os.path.relpath(here, folder).count(os.sep) + 1
        out += [os.path.join(here, d) for d in dirs if d.lower() == name]
        dirs[:] = sorted(d for d in dirs if level < depth - 1 and not d.startswith('.') and d.lower() != name)
    return sorted(out)


def files_in(folder):
    return sorted(os.path.join(r, f) for r, _, fs in os.walk(folder) for f in fs)


class Mod:
    note = ''

    def __init__(self, path, on=True):
        self.path, self.name, self.on = path, os.path.basename(path), on
        romfs = find(path, 'romfs')
        self.romfs = romfs[0] if romfs else None
        rest = [f for f in files_in(path) if not (self.romfs and f.startswith(self.romfs + os.sep))]
        self.code = os.path.isfile(os.path.join(path, PLUGIN))
        self.parts = [f for f in rest if os.path.basename(f).lower() == 'part.json']
        self.shared = [f for f in rest if f.lower().endswith(SHARE)]
        pngs = [f for f in rest if f.lower().endswith('.png')]
        only = all(f.lower().endswith(('.png', '.txt', '.md', '.url')) for f in rest)          # (a pack of pictures, not a program that has some)
        self.pictures = pngs if only and not (self.parts or self.romfs or self.code) else []
        self.made = os.path.isfile(os.path.join(path, MADE))
        self.exefs = bool(find(path, 'exefs')) and not self.made
        self.other_code = not self.code and any(os.path.isfile(os.path.join(path, n)) for n in ('plugin.dll', 'plugin.so'))

    @property
    def island(self):
        return bool(self.shared or self.pictures) and not (self.romfs or self.code or self.parts)

    def overlay(self):
        """{path in the game: file}"""
        return {os.path.relpath(f, self.romfs).replace(os.sep, '/'): f for f in files_in(self.romfs)} if self.romfs else {}

    def what(self):
        def many(n, one, more):
            return '%d %s' % (n, one if n == 1 else more)
        if self.island:
            return many(len(self.shared) + len(self.pictures), 'item', 'items') + ' for your island'
        said = []
        if self.romfs:
            said.append('replaces ' + many(len(self.overlay()), 'file', 'files'))
        if self.code:
            said.append('changes how the game works')
        if self.parts:
            said.append(many(len(self.parts), 'new Mii part', 'new Mii parts'))
        return ', '.join(said) or 'nothing the game can use'


def read_list(root):
    out = []
    try:
        with open(os.path.join(root, LIST), encoding='utf-8') as f:
            for line in f.read().splitlines():
                if line[:1] in ('+', '-') and line[1:] and line[1:] not in [n for n, _ in out]:
                    out.append((line[1:], line[0] == '+'))
    except OSError:
        pass
    return out


class Library:
    def __init__(self, build=None, root=None, romfs=None):
        self.build = build or build_dir()
        self.root = root or os.environ.get('TOMO_MODS') or os.path.join(self.build, 'mods')          # (as the game: nnfs.c)
        self._romfs = romfs
        self.load()

    @property
    def game(self):
        if self._romfs is None:
            self._romfs = game_romfs(self.build)
        return self._romfs

    def load(self):
        listed = read_list(self.root)
        have = sorted((d for d in (os.listdir(self.root) if os.path.isdir(self.root) else [])
                       if not d.startswith('.') and os.path.isdir(os.path.join(self.root, d))), key=str.lower)
        names = [(n, on) for n, on in listed if n in have]
        known = {n for n, _ in names}
        names += [(n, True) for n in have if n not in known]
        self.mods = [Mod(os.path.join(self.root, n), on) for n, on in names]

    def save(self):
        os.makedirs(self.root, exist_ok=True)
        tmp = os.path.join(self.root, LIST + '.tmp')
        with open(tmp, 'w', encoding='utf-8', newline='\n') as f:
            f.write(''.join('%s%s\n' % ('+' if m.on else '-', m.name) for m in self.mods))
        os.replace(tmp, os.path.join(self.root, LIST))

    def get(self, name):
        for m in self.mods:
            if m.name.lower() == name.lower():
                return m
        raise ModError('There is no mod called "%s".' % name)

    def turn(self, name, on):
        m = self.get(name)
        before, m.on = m.on, on
        try:
            self.changed()
        except ModError:
            m.on = before
            self.save()
            raise

    def move(self, name, step):
        i = self.mods.index(self.get(name))
        self.mods.insert(min(len(self.mods) - 1, max(0, i + step)), self.mods.pop(i))
        self.changed()

    def remove(self, name):
        m = self.get(name)
        if os.path.islink(m.path):
            os.unlink(m.path)
        else:
            shutil.rmtree(m.path)
        self.mods.remove(m)
        self.changed()

    def changed(self):
        self.save()
        self.refresh()

    # -------------------------------------------------------------------------------------------------------- adding
    def add(self, path):
        """A folder, a .zip / .7z / .rar, or one shared file. Returns the new mod; ModError says why not."""
        path = os.path.abspath(path)
        os.makedirs(self.root, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='.adding-', dir=self.root) as work:
            inside = os.path.join(work, 'x')
            os.mkdir(inside)
            name = os.path.basename(path)
            if os.path.isdir(path):
                copy_tree(path, inside)
            else:
                if path.lower().endswith(SHARE + ('.png',)):
                    shutil.copyfile(path, os.path.join(inside, name))
                else:
                    unpack(path, inside)
                name = os.path.splitext(name)[0]
            inside = only_folder(inside)
            name = self.free_name(name)
            note = self.prepare(inside)
            mod = Mod(inside)
            if not (mod.romfs or mod.code or mod.parts or mod.shared or mod.pictures):
                if mod.exefs:
                    raise ModError('This mod replaces the game\'s own program, which can\'t work in a recompiled game.')
                if mod.other_code:
                    raise ModError('This code mod is made for the other system (%s).' % ('Windows' if LINUX else 'Linux'))
                raise ModError('That is not a mod for this game: there are no game files, code, Mii parts or shared items in it.')
            final = os.path.join(self.root, name)
            shutil.move(inside, final)
        mod = Mod(final)
        mod.note = note
        self.mods.insert(0, mod)                          # (the newest wins; the player can move it)
        try:
            self.changed()
        except ModError:
            self.remove(mod.name)
            raise
        return mod

    def free_name(self, name):
        name = (re.sub(r'[^\w .()&\'-]', '', name).strip(' .') or 'Mod')[:80]
        have, n, out = {m.name.lower() for m in self.mods}, 2, name
        while out.lower() in have or os.path.exists(os.path.join(self.root, out)):
            out = '%s (%d)' % (name, n)
            n += 1
        return out

    def prepare(self, folder):
        """Mods made for the console's program that this project has as its own code. Returns a note for the player."""
        for d in find(folder, 'exefs'):
            main = os.path.join(d, 'main')
            if not os.path.isfile(main):
                continue
            with open(main, 'rb') as f:
                known = REMADE.get(hashlib.sha256(f.read()).hexdigest())
            if known is None:
                continue
            code, places = known
            if not os.path.isfile(os.path.join(self.build, 'work', 'code_mods', code, PLUGIN)):
                raise ModError('This mod needs a newer build of the game: press Build again first.')
            shutil.rmtree(d)                              # (of the copy being added)
            for romfs in find(folder, 'romfs'):
                for old in places:
                    if os.path.isfile(os.path.join(romfs, old)):
                        os.remove(os.path.join(romfs, old))
            with open(os.path.join(folder, MADE), 'w', encoding='utf-8') as f:
                json.dump({'code': code}, f)
            self.take_code(folder)
            return 'It replaces the game\'s program, so the version made for this game is used instead.'
        return ''

    def take_code(self, folder):
        try:
            with open(os.path.join(folder, MADE), encoding='utf-8') as f:
                code = os.path.basename(str(json.load(f)['code']))
        except (OSError, ValueError, KeyError, TypeError):
            return
        for known, places in REMADE.values():
            for moved in places.values() if known == code else ():
                moved = os.path.join(folder, 'romfs', *moved.split('/'))
                if os.path.isfile(moved):
                    os.remove(moved)
        src = os.path.join(self.build, 'work', 'code_mods', code, PLUGIN)
        if os.path.isfile(src):
            put_file(src, os.path.join(folder, PLUGIN))

    # ------------------------------------------------------------------------------------------------------ warnings
    def warnings(self):
        """{mod name: [what the player should know]}"""
        out, first = {m.name: [] for m in self.mods}, {}
        for m in self.mods:
            if m.exefs:
                out[m.name].append('Part of it replaces the game\'s own program. That part can\'t work here.')
            if m.other_code:
                out[m.name].append('Its code is made for the other system.')
            if not m.on or m.island:
                continue
            lost = {}
            for rel in m.overlay():
                if rel in first and rel != SIZES:
                    lost[first[rel]] = lost.get(first[rel], 0) + 1
                else:
                    first[rel] = m.name
            for other, n in lost.items():
                out[m.name].append('%s changes %s and wins. Move this one up to change that.' % (other, 'the same file' if n == 1 else '%d of the same files' % n))
        return out

    # -------------------------------------------------------------------------------------------------------- .merged
    def refresh(self):
        """Makes mods/.merged for the mods that are on. Does nothing when nothing it is made from changed."""
        for m in self.mods:
            if m.made:
                self.take_code(m.path)
        on = [m for m in self.mods if m.on and (m.romfs or m.parts)]
        final = os.path.join(self.root, MERGED)
        if not on:
            if os.path.isdir(final):
                shutil.rmtree(final)
            return
        seen = [str(MERGE_FORMAT), self.game]
        for m in on:
            seen.append('mod ' + m.name)
            for f in list(m.overlay().values()) + sorted(x for p in m.parts for x in files_in(os.path.dirname(p))):
                st = os.stat(f)
                seen.append('%s %d %d' % (os.path.relpath(f, m.path), st.st_size, st.st_mtime_ns))
        stamp = hashlib.sha256('\n'.join(seen).encode()).hexdigest()
        try:
            with open(os.path.join(final, 'stamp'), encoding='ascii') as f:
                if f.read() == stamp:
                    return
        except OSError:
            pass
        with tempfile.TemporaryDirectory(prefix='.merging-', dir=self.root) as work:
            new = os.path.join(work, 'x')
            merge(on, self.game, os.path.join(new, 'romfs'))
            with open(os.path.join(new, 'stamp'), 'w', encoding='ascii') as f:
                f.write(stamp)
            if os.path.isdir(final):
                os.replace(final, os.path.join(work, 'old'))
            os.replace(new, final)


def put_file(src, dst):
    """src at dst as a new file, never written over in place: a running game may have dst loaded, and its code and data would change
    under it. Nothing is done when dst is the same already."""
    if os.path.isfile(dst) and filecmp.cmp(src, dst, shallow=False):
        return
    new = dst + '.new'
    shutil.copyfile(src, new)
    try:
        os.replace(new, dst)
    except PermissionError:                               # Windows, and the game has it loaded: the next start takes it
        os.remove(new)
        if not os.path.isfile(dst):
            raise


def copy_tree(src, dst):
    """Files and folders only: links are left out (a mod must not reach outside its folder)."""
    for here, dirs, files in os.walk(src):
        dirs[:] = [d for d in dirs if not os.path.islink(os.path.join(here, d))]
        to = os.path.join(dst, os.path.relpath(here, src))
        os.makedirs(to, exist_ok=True)
        for f in files:
            if os.path.isfile(os.path.join(here, f)) and not os.path.islink(os.path.join(here, f)):
                shutil.copyfile(os.path.join(here, f), os.path.join(to, f))


def unpack(path, folder):
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as z:
            if sum(i.file_size for i in z.infolist()) > MAX_UNPACKED:
                raise ModError('That file is far too big to be a mod.')
            try:
                z.extractall(folder)                      # (names with .. or a drive are made harmless by zipfile)
            except (RuntimeError, NotImplementedError, zipfile.BadZipFile):
                raise ModError('That zip is damaged or has a password.') from None
        return
    if not path.lower().endswith(('.7z', '.rar', '.tar', '.gz', '.xz', '.tgz')):
        raise ModError('Choose a mod: a folder, a .zip or .7z, or a shared item (.ltd and the like).')
    tools = [[t, '-xf', path, '-C', folder] for t in ('bsdtar', 'tar') if shutil.which(t)]       # (Windows' own tar reads .7z too)
    tools += [[t, 'x', '-y', '-o' + folder, path] for t in ('7z', '7zz', '7za') if shutil.which(t)]
    for cmd in tools:
        r = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if r.returncode == 0 and os.listdir(folder):
            break
    else:
        raise ModError('That file could not be unpacked. Unpack it yourself and add the folder.')
    for here, dirs, files in os.walk(folder):
        for n in dirs + files:
            if os.path.islink(os.path.join(here, n)):
                os.unlink(os.path.join(here, n))


def only_folder(folder):
    """A single folder holding everything is the mod itself (unless it is its romfs)"""
    while True:
        names = [n for n in os.listdir(folder) if n not in ('__MACOSX', '.DS_Store')]
        inner = os.path.join(folder, names[0]) if len(names) == 1 else ''
        if not os.path.isdir(inner) or names[0].lower() in ('romfs', 'exefs', 'atmosphere', 'contents'):
            return folder
        folder = inner


def murmur3(data, h=0):
    def mix(k):
        k = k * 0xcc9e2d51 & 0xffffffff
        return ((k << 15 | k >> 17) & 0xffffffff) * 0x1b873593 & 0xffffffff
    whole = len(data) // 4 * 4
    for (k,) in struct.iter_unpack('<I', data[:whole]):
        h ^= mix(k)
        h = ((h << 13 | h >> 19) & 0xffffffff) * 5 + 0xe6546b64 & 0xffffffff
    if len(data) > whole:
        h ^= mix(int.from_bytes(data[whole:], 'little'))
    h ^= len(data)
    h = (h ^ h >> 16) * 0x85ebca6b & 0xffffffff
    h = (h ^ h >> 13) * 0xc2b2ae35 & 0xffffffff
    return h ^ h >> 16


def read_part(path):
    """part.json -> what merge() needs, checked"""
    folder = os.path.dirname(path)
    try:
        with open(path, encoding='utf-8') as f:
            d = json.load(f)
        name, source, models = d['name'], d['source'], d.get('model') or {}
        ok = re.fullmatch(r'[A-Za-z]\w{0,47}', name) and isinstance(source, str) and isinstance(models, dict)
    except (OSError, ValueError, KeyError, TypeError):
        ok = False
    if not ok:
        raise ModError('A Mii part in this mod is damaged (%s).' % os.path.basename(folder))

    def inside(rel):
        p = os.path.realpath(os.path.join(folder, str(rel)))
        if not p.startswith(os.path.realpath(folder) + os.sep) or not os.path.isfile(p):
            raise ModError('The Mii part %s lacks a file: %s.' % (name, rel))
        return p
    if set(models) != {'ModelUnit'}:
        raise ModError('The Mii part %s is of a kind this can\'t add yet.' % name)
    return {'name': name, 'source': source, 'icon': inside(d['icon']) if d.get('icon') else None, 'model': inside(models['ModelUnit']),
            'settings': d.get('settings') if isinstance(d.get('settings'), dict) else {}}


def rename_model(data, old, new):
    """A model file under another name of the same length (the file has it once, and a name tree with its one model)"""
    a, b = old.encode(), new.encode()
    if len(a) != len(b) or data[:4] != b'FRES':
        raise ModError('A Mii part\'s model is damaged.')
    out = bytearray(data)

    def low(s):                                           # a tree of one name holds the place of the name's lowest 1 bit
        return next(i for i in range(8 * len(s)) if s[len(s) - 1 - i // 8] >> i % 8 & 1)
    for p in [m.start() for m in re.finditer(rb'(?<!\w)' + re.escape(a) + rb'(?!\w)', data)]:
        out[p:p + len(a)] = b
        for m in re.finditer(re.escape(struct.pack('<Q', p - 2)), data):
            q = m.start() - 8
            if q >= 20 and struct.unpack_from('<Ii', data, q - 20) == (1, -1) and struct.unpack_from('<i', data, q)[0] == low(a):
                struct.pack_into('<i', out, q, low(b))
    return bytes(out)


def merge(mods, game, out):
    import nxformats as nx
    import zstandard
    over = {}
    for m in mods:
        for rel, f in m.overlay().items():
            over.setdefault(rel, f)
    lower = {k.lower(): k for k in over}
    made, alike = {}, {}                                  # path -> bytes, unpacked; a new file -> the game's file it is like

    def stock(rel):
        return os.path.join(game, *rel.split('/'))

    def current(rel):
        if rel not in made:
            with open(over[lower[rel.lower()]] if rel.lower() in lower else stock(rel), 'rb') as f:
                data = f.read()
            made[rel] = nx.unzs(data) if rel.endswith('.zs') else data
        return made[rel]
    parts = [read_part(p) for m in mods for p in m.parts]
    if parts:
        add_parts(parts, stock, current, made, alike)

    def size(path):
        with open(path, 'rb') as f:
            if not path.endswith('.zs'):
                return f.seek(0, 2)
            data = f.read()
        n = zstandard.get_frame_parameters(data).content_size
        return n if n < 1 << 60 else len(nx.unzs(data))
    with open(stock(SIZES), 'rb') as f:
        table = nx.SizeTable(nx.unzs(f.read()))
    for m in mods:                                        # sizes a mod itself asks for
        own = m.overlay().get(SIZES)
        if own:
            try:
                with open(own, 'rb') as f:
                    theirs = nx.SizeTable(nx.unzs(f.read()))
            except Exception:
                raise ModError('The size table of %s is damaged.' % m.name) from None
            for mine, them in ((table.by_crc, theirs.by_crc), (table.by_name, theirs.by_name)):
                for k, v in them.items():
                    mine[k] = max(v, mine.get(k, 0))
    for rel in sorted(set(over) | set(made)):
        if rel == SIZES:
            continue
        try:
            new = len(made[rel]) if rel in made else size(over[rel])
        except Exception:
            raise ModError('A file of a mod is damaged: %s' % rel) from None
        like = alike.get(rel, rel)
        if not os.path.isfile(stock(like)) or table.get(like) is None:
            continue
        grown = max(0, new - size(stock(like)))
        if grown or like != rel:
            table.set(rel, max(table.get(rel) or 0, table.get(like) + grown * (2 if '.bfres' in rel else 1)))
    made[SIZES] = table.write()
    for rel, data in made.items():
        path = os.path.join(out, *rel.split('/'))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'wb') as f:
            f.write(nx.zs(data, 3) if rel.endswith('.zs') else data)


def add_parts(parts, stock, current, made, alike):
    import nxformats as nx
    import nxtex
    from PIL import Image
    with open(stock(PARTS_TABLE), 'rb') as f:
        plain = nx.byml_read(nx.unzs(f.read()))[1]
    version, rows = nx.byml_read(current(PARTS_TABLE))
    icons = []
    for p in parts:
        name = p['name']
        cannot = ModError('The Mii part %s is of a kind this can\'t add yet.' % name)
        row = next((r for r in plain if r['FileName'] == p['source']), None)
        if row is None or row['Category'] not in SOLID or not row['ModelUnit']['Fmdb']:
            raise cannot
        kind = row['Category']
        if any(r['FileName'].lower() == name.lower() for r in rows):
            raise ModError('Two mods add a Mii part called %s. Turn one of them off.' % name)
        # its number, which a Mii's look keeps: always the same for the same name
        used = {r['PartsIndex'] for r in rows if r['Category'] == kind}
        first = max(r['PartsIndex'] for r in plain if r['Category'] == kind) + 1
        room = 255 - first
        n = murmur3(name.encode())
        index = next((i for i in (first + (n + k) % room for k in range(room)) if i not in used), None)
        if index is None:
            raise ModError('There is no room for another Mii part like %s.' % name)
        new = dict(row, __RowId='Work/Mii/Parts/%s.mii__Parts.gyml' % name, FileName=name, PartsIndex=index, IsVisibleInEditor=True)
        for k, v in p['settings'].items():
            if k in row and k != 'PartsIndex' and type(v) in (bool, int, float) and isinstance(row[k], (bool, int, float)):
                new[k] = type(row[k])(v)
        old = row['ModelUnit']['Fmdb'].split('/')[-3]     # Work/Model/Mii/MiiEar/MiiEar02/output/MiiEar02.fmdb
        look = ('M' + ''.join('0123456789abcdefghijklmnopqrstuvwxyz'[n // 36 ** i % 36] for i in range(7)) + '0' * len(old))[:len(old)]
        rel = 'Model/%s.bfres.zs' % look
        if rel in made or os.path.exists(stock(rel)):
            raise ModError('The Mii part %s can\'t be told apart from another one.' % name)
        if any(re.match(re.escape(old) + r'[_.]', f) for sub in ('Tex', 'Tex/Lo') for f in os.listdir(stock(sub))):
            raise cannot                                  # (it has pictures of its own, which would need new names too)
        with open(p['model'], 'rb') as f:
            data = f.read()
        made[rel] = rename_model(nx.unzs(data) if data[:4] == b'\x28\xb5\x2f\xfd' else data, old, look)
        alike[rel] = 'Model/%s.bfres.zs' % old
        new['ModelUnit'] = dict(row['ModelUnit'], Fmdb=row['ModelUnit']['Fmdb'].replace(old, look))
        if p['icon'] and row['EditorIconName']:
            new['EditorIconName'] = 'MiiEditor_Face_%s_Uit' % name
            try:
                with Image.open(p['icon']) as img:
                    icons.append((new['EditorIconName'], row['EditorIconName'], img.convert('RGBA')))
            except (OSError, ValueError):
                raise ModError('The picture of the Mii part %s is damaged.' % name) from None
        rows.append(new)
        v, order = nx.byml_read(current(PARTS_ORDER % kind))
        order['Order'].append(index)
        made[PARTS_ORDER % kind] = nx.byml_write(v, order)
    rows.sort(key=lambda r: r['__RowId'])
    made[PARTS_TABLE] = nx.byml_write(version, rows)
    if icons:
        made[ICONS] = nxtex.bntx_add(current(ICONS), icons)


def items_of(mod):
    """What an island mod holds: [{file, name, mii}]"""
    return [{'file': os.path.relpath(f, mod.path).replace(os.sep, '/'), 'mii': f.lower().endswith('.ltd'),
             'name': os.path.splitext(os.path.basename(f))[0].replace('_', ' ').strip()} for f in mod.shared + mod.pictures]


def to_island(mod, item, resident):
    """Puts one item of a mod, or everything of it but Miis, into the save. Returns what to tell the player."""
    import islandsave
    island = islandsave.Island()
    items = [i for i in items_of(mod) if (i['file'] == item if item else not i['mii'])]
    if not items:
        raise ModError('Choose which resident each Mii takes the place of.' if not item else 'That item is not there any more.')
    slot = next((i for i, n in island.residents() if n == resident), None)
    added, there, wrong = [], 0, []
    for i in items:
        try:
            added.append(island.add(os.path.join(mod.path, *i['file'].split('/')), slot))
        except ModError as e:
            if len(items) == 1:
                raise
            if 'already' in str(e):
                there += 1
            else:
                wrong.append(str(e))
    if added:
        island.write()
    said = '%s is on your island now.' % added[0] if len(added) == 1 else '%d items are on your island now.' % len(added) if added else ''
    return ' '.join(([said] if said else []) + (['%d %s there already.' % (there, 'was' if there == 1 else 'were')] if there else []) + wrong[:2])


def main(argv):
    as_json = argv[:1] == ['--json']
    argv = argv[as_json:]
    if not argv or argv[0] not in ('list', 'add', 'on', 'off', 'up', 'down', 'remove', 'refresh', 'island') or (argv[0] not in ('list', 'refresh') and len(argv) < 2):
        print(__doc__)
        return 2
    lib, do, arg, note, wrong = Library(), argv[0], ' '.join(argv[1:]), '', ''
    try:
        if do == 'add':
            for p in argv[1:]:
                m = lib.add(p)
                note = '%s: %s.%s' % (m.name, m.what(), ' ' + m.note if m.note else '')
        elif do in ('on', 'off'):
            lib.turn(arg, do == 'on')
        elif do in ('up', 'down'):
            lib.move(arg, -1 if do == 'up' else 1)
        elif do == 'remove':
            lib.remove(arg)
        elif do == 'refresh':
            lib.refresh()
        elif do == 'island':
            who = argv[argv.index('--as') + 1] if '--as' in argv[:-1] else None
            rest = argv[1:argv.index('--as')] if who is not None else argv[1:]
            note = to_island(lib.get(rest[0]), rest[1] if len(rest) > 1 else '', who)
    except ModError as e:
        wrong = str(e)
    except OSError as e:
        wrong = 'That did not work: %s' % (e.strerror or e)
    warn = lib.warnings()
    if as_json:
        residents = []
        try:
            import islandsave
            residents = [n for _, n in islandsave.Island().residents()]
        except ModError:
            pass
        print(json.dumps({'note': note, 'error': wrong, 'residents': residents, 'mods': [
            {'name': m.name, 'on': m.on, 'what': m.what(), 'warnings': warn[m.name], 'island': m.island, 'items': items_of(m) if m.island else []}
            for m in lib.mods]}))
        return 0
    if wrong:
        print(wrong)
        return 1
    if note:
        print(note)
    for m in lib.mods:
        print('%s %s (%s)' % ('   ' if m.island else 'on ' if m.on else 'off', m.name, m.what()))
        for w in warn[m.name]:
            print('      ! ' + w)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
