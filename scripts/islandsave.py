#!/usr/bin/env python3
"""Puts shared Miis, creations and pictures into the player's island (the Mods screen's "Add to my island").

    python scripts/islandsave.py residents
    python scripts/islandsave.py add <file> [--as <resident to replace>]

Reads the files ShareMii (github.com/Star-F0rce/ShareMii, GPL-3.0) defined: .ltd a Mii, .ltdf food, .ltdc clothes, .ltdg treasures;
any picture becomes a treasure. A Mii takes the place of a resident (its home, friends and level stay the resident's). Nothing is
written before every check passed, and the save as it was is kept beside it (save.before_import). The game must be closed."""
import os
import secrets
import shutil
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)
from modlib import LINUX, ModError, build_dir, murmur3  # noqa: E402

ZSTD = b'\x28\xb5\x2f\xfd'
MAX_FILE = 12 << 20
H = lambda s: murmur3(s.encode())
words = lambda s: [int(x, 16) for x in s.split()]
NAMED = 128                                               # bytes of a creation's name in the save


class Kind:
    def __init__(self, word, code, slots, side, fields, names, sizes, state, source, number, source_on, tag, vector=None):
        self.word, self.code, self.slots, self.side, self.fields, self.names, self.sizes = word, code, slots, side, words(fields), words(names), sizes
        self.state, self.source, self.number, self.source_on, self.tag, self.vector = state, source, number, source_on, tag, vector


FOOD = Kind('Food', 0, 99, 384, '307feefa 6f93ffbd 5ca9336e f768620a 5af04beb 2db168c5 634800ae dd8d6c5a af1186cf 58e6aad3', '408494f5 ba0f4baf',
            (128, 128), 0xf4a39965, 0x3558b77f, 0x6d48f8e2, 0x56934941, 1)
CLOTH = Kind('Cloth', 1, 299, 512, 'c81545fe 2fb9146d 7a31ef97 7eec35e9 5e32fd3f 0dbabe27 71621c98 2d271339 cdf31eb5 2823dbd3', '40710642 cf9a13ea',
             (128, 128), 0xaf129c33, 0x59bfa9d3, 0x89f25cac, 0xb42fc2e3, 3)
GOODS = Kind('Goods', 2, 99, 512, '3faa2222 823f8297 7ecc8a60 88dc1d43 8896ddd6 bff29472 5d965762 78d39208 53c762b0 40d2c6fe c0a6c046 ae373b0d '
             '7d5ffbb7 9e978f5e f6349929 9038cdd0 9a59f58a', '2f793eb1 f655b33a f36a5a0b a66367eb', (128, 128, 64, 128),
             0x1a9c00fe, 0x70d10a48, 0x56202100, 0x56934941, 2, 0xf36c4e28)
KINDS = {'.ltdf': FOOD, '.ltdc': CLOTH, '.ltdg': GOODS}
FLAGS = (0x634800ae, 0x71621c98, 0x9e978f5e)              # fields that are bits
ON, OFF = 0x1d7fadf4, 0xafff8aa5
# a picture as a treasure: what a treasure drawn in the game's own workshop has
TREASURE = (126134492, 3069107721, 3772643151, 789236103, 433334030, 433334030, 433334030, 932497769, 2361771928, 3069107721, 3069107721,
            0, 0, 0, 4129316317, 1433915005, 500)

LOOK, NAME, CALL = 0x881ca27a, H('Mii.Name.Name'), H('Mii.Name.HowToCallName')
LOVE, LEVEL, PAINT = 0xdfc82223, 0x9999b7d9, 0x5e32adf4
DETAILS = [H('Mii.CharacterParam.' + n) for n in ('Sociability', 'Audaciousness', 'Activeness', 'Commonsense', 'Gaiety')] \
    + [H('Mii.Voice.' + n) for n in ('Formant', 'Speed', 'Intonation', 'Pitch', 'Tension', 'PresetType')] \
    + [0x236e2d73, 0xf3c3de59, 0x660c5247, 0x5d7d3f45, 0xab8ae08b, 0x2545e583, 0x6cf484f4]
PAINT_FIELDS = [H('UGC.FacePaint.' + n) for n in ('Price', 'TextureSourceType', 'State')] + [0xffc750b6, 0xa56e42ec]
RESIDENTS = 70


class Save:
    """One of the game's .sav files: a table of (name hash, place) and the values"""
    def __init__(self, path):
        self.path = path
        with open(path, 'rb') as f:
            self.d = bytearray(f.read())
        if len(self.d) < 0x40 or self.d[:4] != b'\x04\x03\x02\x01':
            raise ModError('The island\'s save is damaged or of a kind this does not know.')
        self.at = dict(struct.iter_unpack('<II', bytes(self.d[0x20:struct.unpack_from('<I', self.d, 8)[0]])))

    def place(self, h, i, size):
        at = self.at.get(h)
        if at is None or not 0 < at < len(self.d) - 4:
            raise ModError('This save is not laid out the way shared items are made for.')
        n = struct.unpack_from('<I', self.d, at)[0]
        if not 0 <= i < n or at + 4 + n * size > len(self.d):
            raise ModError('There is no place number %d in this save.' % i)
        return at + 4 + i * size

    def get(self, h, i, size=4):
        p = self.place(h, i, size)
        return bytes(self.d[p:p + size])

    def put(self, h, i, raw):
        p = self.place(h, i, len(raw))
        self.d[p:p + len(raw)] = raw

    def num(self, h, i):
        return struct.unpack('<i', self.get(h, i))[0]

    def put_num(self, h, i, v):
        self.put(h, i, struct.pack('<I', v & 0xffffffff))

    def put_bit(self, h, i, on):
        at = self.at.get(h)
        if at is None or i >= struct.unpack_from('<I', self.d, at)[0]:
            raise ModError('This save is not laid out the way shared items are made for.')
        p = at + 4 + i // 8
        self.d[p] = self.d[p] & ~(1 << i % 8) | bool(on) << i % 8


def words_of(raw):
    return raw.decode('utf-16-le', 'replace').split('\0')[0]


def text(s, size):
    return s.encode('utf-16-le')[:size - 2].ljust(size, b'\0')


def userdata():
    if LINUX:
        data = os.environ.get('XDG_DATA_HOME') or os.path.join(os.path.expanduser('~'), '.local', 'share')
        return os.path.join(data, 'tomodachi-recomp', 'userdata')
    return os.path.join(build_dir(), 'userdata')


def game_running():
    if LINUX:
        for p in os.listdir('/proc'):
            try:
                if p.isdigit() and os.path.basename(os.readlink('/proc/%s/exe' % p)).startswith(('tomodachi_native', 'Koharu: ')):
                    return True
            except OSError:
                pass
        return False
    try:
        return 'tomodachi_native' in subprocess.run(['tasklist', '/fo', 'csv', '/nh'], capture_output=True, text=True, creationflags=0x08000000).stdout
    except OSError:
        return False


class Island:
    def __init__(self, folder=None):
        self.folder = os.path.join(folder or userdata(), 'save')
        if not all(os.path.isfile(os.path.join(self.folder, n)) for n in ('Player.sav', 'Mii.sav')):
            raise ModError('There is no island yet. Start the game, make your first Mii and let it save, then come back.')
        self.player, self.mii = (Save(os.path.join(self.folder, n)) for n in ('Player.sav', 'Mii.sav'))
        self.files = {}

    def residents(self):
        """[(place, name)]"""
        return [(i, n) for i, n in self.looks() if n.strip()]

    def looks(self):                                      # (with the nameless ones the game keeps for itself)
        return [(i, words_of(self.mii.get(NAME, i, 64))) for i in range(RESIDENTS) if any(self.look(i)[:16])]

    def look(self, i):                                    # (stored with its length, 152, before it)
        raw = self.mii.get(LOOK, i, 156)
        if raw[:4] != b'\x98\0\0\0':
            raise ModError('This save is not laid out the way shared items are made for.')
        return raw[4:]

    # ------------------------------------------------------------------------------------------------------ creations
    def has(self, kind, name):
        return any(self.player.num(kind.state, i) == ON and words_of(self.player.get(kind.names[0], i, NAMED)) == name for i in range(kind.slots))

    def creation(self, kind, fields, vector, names, pictures):
        p = self.player
        free = next((i for i in range(kind.slots) if p.num(kind.state, i) & 0xffffffff == OFF and not os.path.exists(
            os.path.join(self.folder, 'Ugc', 'Ugc%s%03d.canvas.zs' % (kind.word, i)))), None)
        if free is None:
            raise ModError('Your island has no room for another creation of this kind.')
        for h, v in zip(kind.fields, fields):
            p.put_bit(h, free, v & 0xff) if h in FLAGS else p.put_num(h, free, v)
        if kind.vector:
            p.put(kind.vector, free, vector)
        for h, raw in zip(kind.names, names):
            p.put(h, free, raw)
        p.put_num(kind.state, free, ON)
        p.put_num(kind.source, free, kind.source_on)
        p.put(kind.number, free, bytes([free, 0, kind.tag, 0]))
        for end, data in zip(('.canvas.zs', '.ugctex.zs', '_Thumb.ugctex.zs'), pictures):
            self.files['Ugc%s%03d%s' % (kind.word, free, end)] = data
        return free

    def add_shared(self, path, kind):
        with open(path, 'rb') as f:
            d = f.read(MAX_FILE + 1)
        head = 4 + 4 * len(kind.fields) + 20
        damaged = ModError('%s is damaged.' % os.path.basename(path))
        at = head + 4 + sum(kind.sizes)
        if len(d) > MAX_FILE or d[:1] != bytes([kind.code]) or d[head:head + 4] != b'\xa2' * 4 or d[at:at + 8] != b'\xa3' * 4 + ZSTD:
            raise damaged
        cuts = [at]
        for mark in (b'\xa4' * 4 + ZSTD, b'\xa5' * 4 + ZSTD):
            cuts.append(d.find(mark, cuts[-1] + 8))
        if min(cuts) < 0:
            raise damaged
        pictures = (d[cuts[0] + 4:cuts[1]], d[cuts[1] + 4:cuts[2]], d[cuts[2] + 4:])
        import nxformats as nx
        try:
            sizes = [len(nx.unzs(x)) for x in pictures]
        except Exception:
            raise damaged from None
        if sizes != [262144, kind.side * kind.side // 2 + (-(kind.side * kind.side // 2) % 32768 if kind.side == 384 else 0), 65536]:
            raise damaged
        names, p = [], head + 4
        for n in kind.sizes:
            names.append(d[p:p + n])
            p += n
        name = words_of(names[0])
        if not name.strip():
            raise damaged
        if self.has(kind, name):
            raise ModError('%s is on your island already.' % name)
        fields = struct.unpack_from('<%dI' % len(kind.fields), d, 4)
        self.creation(kind, fields, d[4 + 4 * len(fields):16 + 4 * len(fields)], names, pictures)
        return name

    def add_picture(self, path):
        from PIL import Image
        name = os.path.splitext(os.path.basename(path))[0].replace('_', ' ').strip()[:15] or 'Picture'
        if self.has(GOODS, name):
            raise ModError('%s is on your island already.' % name)
        try:
            with Image.open(path) as f:
                img = f.convert('RGBA')
        except (OSError, ValueError, Image.DecompressionBombError):
            raise ModError('%s is not a picture.' % os.path.basename(path)) from None
        side = max(img.size)
        square = Image.new('RGBA', (side, side), (0, 0, 0, 0))
        square.paste(img, ((side - img.width) // 2, (side - img.height) // 2))
        self.creation(GOODS, TREASURE, struct.pack('<3f', 1, 1, 1), [text(name, 128), bytes(128), text('', 64), bytes(128)], drawn(square))
        return name

    # ----------------------------------------------------------------------------------------------------------- Miis
    def add_mii(self, path, slot):
        with open(path, 'rb') as f:
            d = f.read(MAX_FILE + 1)
        damaged = ModError('%s is damaged, or an older kind of Mii file. Open and save it in ShareMii first.' % os.path.basename(path))
        if not 427 <= len(d) <= MAX_FILE or d[0] != 3 or struct.unpack_from('<I', d, 4)[0] != 152 or not any(d[8:24]):
            raise damaged
        look, details = bytearray(d[8:160]), struct.unpack_from('<18i', d, 160)
        names, calls, love = d[232:296], d[296:424], d[424:427]
        name = words_of(names)
        if not name.strip() or not all(0 <= x <= 8 for x in details[:5]) or not all(-200 <= x <= 200 for x in details[5:10]) \
                or not (0 <= details[14] <= 9999 and 0 <= details[15] <= 31 and 0 <= details[17] <= 12):
            raise damaged
        paint = None
        if d[1] == 1 and d[2] == 1:
            a = d.find(b'\xa3' * 4 + ZSTD, 427)
            b = d.find(b'\xa4' * 4 + ZSTD, a + 8)
            if a < 0 or b < 0:
                raise damaged
            paint = (d[a + 4:b], d[b + 4:])
        m, p = self.mii, self.player
        home = dict(self.residents())
        if slot not in home:
            raise ModError('Choose the resident this Mii takes the place of.')
        others = [self.look(i)[:16] for i, _ in self.looks() if i != slot]
        if look[8] & 0xc0 != 0x80 or bytes(look[:16]) in others:         # the game calls a save with a doubled or odd id damaged
            new = bytearray(secrets.token_bytes(16))
            new[8] = new[8] & 0x3f | 0x80
            look[:16] = new
        now = m.num(PAINT, slot)
        if paint:
            look[39] = 1
            if not 0 <= now < RESIDENTS:
                taken = {m.num(PAINT, i) for i in range(RESIDENTS)}
                now = next((i for i in range(RESIDENTS) if i not in taken), None)
                if now is None:
                    raise ModError('Your island has no room for another painted face.')
            m.put_num(PAINT, slot, now)
            for h, v in zip(PAINT_FIELDS, (500, 0x56934941, ON, 0x8000, now | 0x80000)):
                p.put_num(h, now, v)
            for end, data in zip(('.canvas.zs', '.ugctex.zs'), paint):
                self.files['UgcFacePaint%03d%s' % (now, end)] = data
        elif 0 <= now < RESIDENTS:
            m.put_num(PAINT, slot, -1)
            for h, v in zip(PAINT_FIELDS, (0, 0xb6eede09, OFF, 0, 0)):
                p.put_num(h, now, v)
        m.put(LOOK, slot, struct.pack('<I', 152) + look)
        for h, v in zip(DETAILS, details):
            m.put_num(h, slot, v)
        m.put(NAME, slot, names)
        m.put(CALL, slot, calls)
        if m.num(LEVEL, slot) < 2:                        # (who it can fall for; later that is the island's story)
            for k in range(3):
                m.put_bit(LOVE, slot * 3 + k, love[k])
        return name

    def add(self, path, slot=None):
        end = os.path.splitext(path)[1].lower()
        if end == '.ltd':
            return self.add_mii(path, slot)
        if end in KINDS:
            return self.add_shared(path, KINDS[end])
        if end == '.png':
            return self.add_picture(path)
        raise ModError('%s: houses, floors and things outdoors can\'t be added yet.' % os.path.basename(path))

    def write(self):
        if game_running():
            raise ModError('Close the game first, or it will save over this.')
        old = self.folder + '.before_import'
        new = self.folder + '.importing'
        for d in (old, new):
            if os.path.isdir(d):
                shutil.rmtree(d)                          # (this tool's own, from last time)
        shutil.copytree(self.folder, new)
        for s in (self.player, self.mii):
            with open(os.path.join(new, os.path.basename(s.path)), 'wb') as f:
                f.write(s.d)
        os.makedirs(os.path.join(new, 'Ugc'), exist_ok=True)
        for n, data in self.files.items():
            with open(os.path.join(new, 'Ugc', n), 'wb') as f:
                f.write(data)
        os.replace(self.folder, old)
        os.replace(new, self.folder)


def drawn(square):
    """A square RGBA picture as the three files of a creation: what the workshop edits, what is shown, the small one"""
    from PIL import Image
    import nxformats as nx
    import nxtex as t
    linear = [round(255 * (x / 255 / 12.92 if x <= 10 else ((x / 255 + .055) / 1.055) ** 2.4)) for x in range(256)]
    big, small = (square.resize((n, n), Image.LANCZOS) for n in (512, 256))
    big, small = (x.point(linear * 3 + list(range(256))) for x in (big, small))
    return [nx.zs(x) for x in (t.swizzle(small.tobytes(), 1024, 256, 16, 4), t.swizzle(t.bc(big, 1), 1024, 128, 8, 4), t.swizzle(t.bc(small, 3), 1024, 64, 16, 3))]


def main(argv):
    try:
        if argv[:1] == ['residents']:
            for i, n in Island().residents():
                print(n)
            return 0
        if argv[:1] == ['add'] and len(argv) in (2, 4):
            island = Island()
            slot = next((i for i, n in island.residents() if argv[2] == '--as' and n == argv[3]), None) if len(argv) == 4 else None
            name = island.add(argv[1], slot)
            island.write()
            print('%s is on your island.' % name)
            return 0
    except ModError as e:
        print(e)
        return 1
    print(__doc__)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
