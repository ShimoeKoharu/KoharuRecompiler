"""tools/extract/dump_folder.py from end to end, on a cartridge image made here with made-up keys. No game files needed."""
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
import unittest

from Crypto.Cipher import AES

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOL = os.path.join(REPO, 'tools', 'extract', 'dump_folder.py')
HEADER_KEY, AREA_KEY, BODY_KEY = bytes(range(32)), b'A' * 16, b'B' * 16
NONE = 0xFFFFFFFF


def xts_encrypt(data):
    k1, k2 = AES.new(HEADER_KEY[:16], AES.MODE_ECB), AES.new(HEADER_KEY[16:], AES.MODE_ECB)
    out = bytearray()
    for s in range(len(data) // 0x200):
        tweak = int.from_bytes(k2.encrypt(s.to_bytes(16, 'big')), 'little')
        for b in range(0, 0x200, 16):
            t = tweak.to_bytes(16, 'little')
            out += bytes(x ^ y for x, y in zip(k1.encrypt(bytes(x ^ y for x, y in zip(data[s * 0x200 + b:s * 0x200 + b + 16], t))), t))
            tweak <<= 1
            if tweak >> 128:
                tweak = (tweak & ((1 << 128) - 1)) ^ 0x87
    return bytes(out)


def pad(data, n=0x200):
    return data + b'\0' * (-len(data) % n)


def partition(magic, files):
    """PFS0 (ExeFS) or HFS0 (cartridge)"""
    entry = 24 if magic == b'PFS0' else 0x40
    names, table, body = b'', b'', b''
    for name, data in files.items():
        table += struct.pack('<QQI', len(body), len(data), len(names)).ljust(entry, b'\0')
        names += name.encode() + b'\0'
        body += data
    return struct.pack('<4sIII', magic, len(files), len(names), 0) + table + names + body


def romfs(name, data):
    """one folder, Layout, with one file"""
    def node(fmt, values, text):
        return pad(struct.pack(fmt, *values) + text.encode(), 4)
    root = node('<6I', (0, NONE, 24, NONE, NONE, 0), '')
    dirs = root + node('<6I', (0, NONE, NONE, 0, NONE, 6), 'Layout')
    files = node('<IIQQII', (24, NONE, 0, len(data), NONE, len(name)), name)
    head = 0x50
    return struct.pack('<10Q', head, 0, 0, head, len(dirs), 0, 0, head + len(dirs), len(files), head + len(dirs) + len(files)) + dirs + files + data


def program_nca(title=0x010051F0207B2000):
    sections = [(1, pad(partition(b'PFS0', {'main': b'MAIN' * 9, 'sdk': b'SDK', 'main.npdm': b'NPDM'}))),
                (0, pad(romfs('a.bin', b'hello romfs')))]
    head, body, at = bytearray(0xC00), b'', 0xC00
    head[0x200:0x204] = b'NCA3'
    head[0x210:0x218] = struct.pack('<Q', title)
    head[0x300:0x340] = AES.new(AREA_KEY, AES.MODE_ECB).encrypt(b'\0' * 32 + BODY_KEY + b'\0' * 16)
    for i, (fs_type, data) in enumerate(sections):
        head[0x240 + i * 16:0x248 + i * 16] = struct.pack('<II', at // 0x200, (at + len(data)) // 0x200)
        fs = 0x400 + i * 0x200
        head[fs + 2], head[fs + 4] = fs_type, 3
        if fs_type == 0:
            head[fs + 8:fs + 12] = b'IVFC'
        body += AES.new(BODY_KEY, AES.MODE_CTR, nonce=b'', initial_value=at >> 4).encrypt(data)
        at += len(data)
    return xts_encrypt(bytes(head)) + body


def xci(nca, name=None):
    name = name or hashlib.sha256(nca).hexdigest()[:32] + '.nca'
    root = partition(b'HFS0', {'secure': partition(b'HFS0', {name: nca})})
    head = bytearray(0x200)
    head[0x100:0x104] = b'HEAD'
    head[0x130:0x138] = struct.pack('<Q', 0x200)
    return bytes(head) + root


class DumpFolder(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        self.keys = self.write('prod.keys', ('header_key = %s\nkey_area_key_application_00 = %s\n' % (HEADER_KEY.hex(), AREA_KEY.hex())).encode())
        self.out = os.path.join(self.dir, 'my dump')

    def write(self, name, data):
        path = os.path.join(self.dir, name)
        with open(path, 'wb') as f:
            f.write(data)
        return path

    def run_tool(self, *packages):
        env = dict(os.environ, SSBU_PROD_KEYS=self.keys, HOME=self.dir)
        return subprocess.run([sys.executable, TOOL] + list(packages) + [self.out], env=env, capture_output=True, text=True)

    def assertNothingWritten(self, r, words):
        self.assertNotEqual(r.returncode, 0)
        self.assertIn(words, r.stderr)
        self.assertNotIn('Traceback', r.stderr)
        self.assertFalse(os.path.exists(self.out) or os.path.exists(self.out + '.partial'))

    def test_cartridge_becomes_a_dump_folder(self):
        r = self.run_tool(self.write('Game [010051F0207B2000][v0].xci', xci(program_nca())))
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(os.path.join(self.out, 'exefs', 'main'), 'rb') as f:
            self.assertEqual(f.read(), b'MAIN' * 9)
        with open(os.path.join(self.out, 'romfs', 'Layout', 'a.bin'), 'rb') as f:
            self.assertEqual(f.read(), b'hello romfs')
        self.assertFalse(os.path.exists(self.out + '.partial'))

    def test_damaged_cartridge(self):
        nca = program_nca()
        name = hashlib.sha256(nca).hexdigest()[:32] + '.nca'
        bad = nca[:-5] + bytes([nca[-5] ^ 1]) + nca[-4:]
        self.assertNothingWritten(self.run_tool(self.write('g.xci', xci(bad, name))), 'damaged')

    def test_another_game(self):
        self.assertNothingWritten(self.run_tool(self.write('g.xci', xci(program_nca(0x0100000000010000)))), 'another title')

    def test_two_base_games(self):
        a, b = (self.write(n, xci(program_nca())) for n in ('a.xci', 'b.xci'))
        self.assertNothingWritten(self.run_tool(a, b), 'neither file is an update')

    def test_same_file_twice_is_the_base_alone(self):
        path = self.write('g.xci', xci(program_nca()))
        r = self.run_tool(path, path, '--exefs-only')
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(os.listdir(self.out), ['exefs'])

    def test_old_keys(self):
        self.write('prod.keys', ('header_key = %s\n' % HEADER_KEY.hex()).encode())
        self.assertNothingWritten(self.run_tool(self.write('g.xci', xci(program_nca()))), 'key_area_key_application_00')

    def test_not_a_package(self):
        self.assertNothingWritten(self.run_tool(self.write('g.nsp', b'PK\x03\x04' + b'x' * 600)), 'ZIP')


if __name__ == '__main__':
    unittest.main()
