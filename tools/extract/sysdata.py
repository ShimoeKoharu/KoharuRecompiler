"""Parts of the console's own system that a game needs (Miitopia: the Mii parts and the Mii maker), out of files you have.

    python sysdata.py <.xci or firmware folder> [...] --out <folder> <title id> ...

A cartridge image carries a whole system update beside the game; a dumped firmware folder (loose .nca files) works as well. The
files of a data title go to <out>/<title id>/, those of a program to <out>/<title id>/exefs and romfs. Nothing is written to the
sources. Keys: see romfs_extract.py. Exit code 0: everything was found, 1: something is missing.
"""
import os
import struct
import sys

from Crypto.Cipher import AES

import romfs_extract as rx

AREAS = ('key_area_key_application_%02x', 'key_area_key_ocean_%02x', 'key_area_key_system_%02x')
PROGRAM, DATA, PUBLIC_DATA = 0, 4, 5


class SystemNca:
    """One NCA inside `path` at `start`; only what system titles use (key area, CTR sections without a patch)."""

    def __init__(self, path, start, size):
        self.path, self.start, self.size = path, start, size
        with open(path, 'rb') as f:
            f.seek(start)
            raw = f.read(0xC00)
        h = rx.xts_decrypt(rx.require_key('header_key'), raw, 0) if len(raw) == 0xC00 else b''
        self.ok = h[0x200:0x204] == b'NCA3' and not any(h[0x230:0x240]) and h[0x207] < 3
        if not self.ok:
            return
        self.type = h[0x205]
        self.title_id, = struct.unpack('<Q', h[0x210:0x218])
        self.sdk = struct.unpack('<I', h[0x21C:0x220])[0]
        self.key_name = AREAS[h[0x207]] % max(max(h[0x206], h[0x220]) - 1, 0)
        self.area = h[0x300:0x340]
        self.sections = []
        for i in range(4):
            a, b = struct.unpack('<II', h[0x240 + i * 16:0x248 + i * 16])
            if b:
                fs = h[0x400 + i * 0x200:0x600 + i * 0x200]
                self.sections.append({'offset': a * 0x200, 'fs': fs, 'type': fs[2], 'crypto': fs[4], 'ctr': fs[0x140:0x148][::-1]})

    def read(self, sec, offset, size):
        if size <= 0:
            return b''
        at = sec['offset'] + offset
        first = at & ~0xF
        with open(self.path, 'rb') as f:
            f.seek(self.start + first)
            data = f.read((at - first + size + 15) & ~0xF)
        if sec['crypto'] != 1:
            key = AES.new(rx.require_key(self.key_name), AES.MODE_ECB).decrypt(self.area)[0x20:0x30]
            data = AES.new(key, AES.MODE_CTR, nonce=b'', initial_value=int.from_bytes(sec['ctr'] + struct.pack('>Q', first >> 4), 'big')).decrypt(data)
        return data[at - first:at - first + size]

    def files(self, sec):
        """-> (relative path, offset in the section, size) of every file"""
        fs = sec['fs']
        if sec['type'] == 0:                                         # RomFS: level 6 of its IVFC tree
            level6, = struct.unpack_from('<Q', fs, 8 + 0x10 + 5 * 0x18)
            view = type('View', (), {'read': lambda _, o, n: self.read(sec, o, n)})()
            return [(p.lstrip('/'), o, n) for p, o, n in rx.walk(view, level6)]
        base, = struct.unpack_from('<Q', fs, 0x40)                   # PFS0, behind its hash table
        magic, count, strings, _ = struct.unpack('<4sIII', self.read(sec, base, 16))
        if magic != b'PFS0' or count > 64 or strings > 1 << 16:
            raise ValueError('the keys do not fit this file')
        table = self.read(sec, base + 16, count * 24 + strings)
        names, data = table[count * 24:], base + 16 + count * 24 + strings
        out = []
        for i in range(count):
            o, n, s = struct.unpack_from('<QQI', table, i * 24)
            out.append((names[s:names.index(b'\0', s)].decode(), data + o, n))
        return out


def ncas(source):
    """Every system NCA of a cartridge image or of a firmware folder."""
    if os.path.isdir(source):
        for name in sorted(os.listdir(source)):
            path = os.path.join(source, name)
            if os.path.isdir(path):                                  # an emulator's folder: x.nca/00
                path = os.path.join(path, '00')
            if name.endswith('.nca') and os.path.isfile(path):
                yield SystemNca(path, 0, os.path.getsize(path))
        return
    with open(source, 'rb') as f:
        f.seek(0x100)
        if f.read(4) != b'HEAD':                                     # .nsp, .nsz: no system in there
            return
        f.seek(0x130)
        root = rx.hfs0_files(f, struct.unpack('<Q', f.read(8))[0])
        update = rx.hfs0_files(f, root['update'][0]) if 'update' in root else {}
    for name, (start, size) in update.items():
        if name.endswith('.nca'):
            yield SystemNca(source, start, size)


def find(sources, ids):
    """-> {title id: SystemNca}, the newest of each"""
    found = {}
    for source in sources:
        for n in ncas(source):
            if n.ok and n.title_id in ids and n.type in (PROGRAM, DATA, PUBLIC_DATA) and (n.title_id not in found or n.sdk > found[n.title_id].sdk):
                found[n.title_id] = n
    return found


def write(nca, folder):
    """Writes the files of a title; the folder appears only when everything is in it."""
    part, count = folder + '.part', 0
    for sec in nca.sections:
        sub = {0: 'romfs', 1: 'exefs'}[sec['type']] if nca.type == PROGRAM else ''
        files = nca.files(sec)
        if sub == 'exefs' and not any(name == 'main' for name, _, _ in files):
            continue                                                 # (the third section of a program: its logo)
        for name, offset, size in files:
            path = os.path.normpath(os.path.join(part, sub, name))
            if not path.startswith(os.path.normpath(part) + os.sep):
                raise ValueError('a file name that is not allowed')
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'wb') as f:
                for at in range(0, size, 1 << 22):
                    f.write(nca.read(sec, offset + at, min(1 << 22, size - at)))
            count += 1
    os.replace(part, folder)
    return count


def extract(sources, ids, out, say=print):
    """-> the title ids that were not found. What is already there stays."""
    want = [i for i in ids if not os.path.isdir(os.path.join(out, '%016x' % i))]
    found = find(sources, want) if want else {}
    for i, nca in found.items():
        os.makedirs(out, exist_ok=True)
        say('system title %016x: %d files' % (i, write(nca, os.path.join(out, '%016x' % i))))
    return [i for i in want if i not in found]


def main():
    a = sys.argv[1:]
    k = a.index('--out')
    missing = extract(a[:k], [int(x, 16) for x in a[k + 2:]], a[k + 1])
    for i in missing:
        print('system title %016x: not found' % i)
    sys.exit(1 if missing else 0)


if __name__ == '__main__':
    main()
