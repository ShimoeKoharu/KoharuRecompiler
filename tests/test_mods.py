"""The Mods screen's tools (modlib.py, islandsave.py, nxformats.py, nxtex.py) with made-up files: no game files needed."""
import json
import os
import struct
import sys
import tempfile
import unittest
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'scripts'))
import islandsave  # noqa: E402
import modlib  # noqa: E402
import nxformats as nx  # noqa: E402
import nxtex  # noqa: E402
try:
    import zstandard  # noqa: F401
    from PIL import Image
    FULL = True
except ImportError:
    FULL = False


def write(path, data=b'x'):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data)
    return path


class Formats(unittest.TestCase):
    def test_a_table_comes_back_as_it_was(self):
        root = {'a': [1, -2, 1.5, True, None, 'text'], 'b': {'c': nx.U32(4000000000), 'd': nx.S64(-1 << 40), 'e': nx.F64(.1)},
                'h': nx.Hashed({7: 'x', 3: [nx.Blob(b'12345')]}), 'empty': []}
        data = nx.byml_write(7, root)
        version, back = nx.byml_read(data)
        self.assertEqual((version, back), (7, root))
        self.assertIsInstance(back['b']['c'], nx.U32)
        self.assertEqual(nx.byml_write(version, back), data)

    def test_sizes(self):
        t = nx.SizeTable(b'RESTBL' + struct.pack('<IIII', 1, 16, 0, 1) + b'a/b.x'.ljust(16, b'\0') + struct.pack('<I', 5))
        t.set('a/b.x.zs', 6)
        t.set('c/d.zs', 9)
        t = nx.SizeTable(t.write())
        self.assertEqual((t.get('a/b.x'), t.get('c/d'), t.get('no')), (6, 9, None))

    def test_swizzle_is_undone(self):
        for width, rows, unit, log2 in ((400, 30, 16, 2), (1024, 256, 16, 4), (48, 5, 16, 0), (1024, 128, 8, 4)):
            data = bytes((i * 7 + i // 251) & 255 for i in range(width * rows))
            self.assertEqual(nxtex.unswizzle(nxtex.swizzle(data, width, rows, unit, log2), width, rows, unit, log2), data)

    def test_name_hash(self):                             # known answers of MurmurHash3 x86 32
        self.assertEqual([modlib.murmur3(b''), modlib.murmur3(b'hello'), modlib.murmur3(b'hello, world')], [0, 0x248bfa47, 0x149bbb7f])


class Folder(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        self.game = os.path.join(self.dir, 'game')
        table = b'RESTBL' + struct.pack('<IIII', 1, 16, 1, 0) + struct.pack('<II', __import__('zlib').crc32(b'Tex/a.bntx'), 1000)
        if FULL:
            write(os.path.join(self.game, *modlib.SIZES.split('/')), nx.zs(table))
            write(os.path.join(self.game, 'Tex', 'a.bntx.zs'), nx.zs(b'1' * 100))
        self.lib = self.library()

    def library(self):
        return modlib.Library(build=os.path.join(self.dir, 'build'), root=os.path.join(self.dir, 'mods'), romfs=self.game)

    def zip(self, name, **files):
        path = os.path.join(self.dir, name)
        with zipfile.ZipFile(path, 'w') as z:
            for n, data in files.items():
                z.writestr(n.replace('__', '/'), data)
        return path

    def sizes(self):
        with open(os.path.join(self.dir, 'mods', '.merged', 'romfs', *modlib.SIZES.split('/')), 'rb') as f:
            return nx.SizeTable(nx.unzs(f.read()))


@unittest.skipUnless(FULL, 'needs zstandard and Pillow')
class Library(Folder):
    def test_add_order_switch_remove(self):
        big = nx.zs(b'2' * 400)
        a = self.lib.add(self.zip('One.zip', **{'One__romfs__Tex__a.bntx.zs': big, 'One__readme.txt': b'hi'}))
        b = self.lib.add(self.zip('Two.zip', **{'romfs__Tex__a.bntx.zs': nx.zs(b'3' * 150)}))
        self.assertEqual([m.name for m in self.library().mods], ['Two', 'One'])
        self.assertIn('Two', self.lib.warnings()['One'][0])
        self.assertEqual(self.lib.warnings()['Two'], [])
        self.assertEqual(self.sizes().get('Tex/a.bntx'), 1050)            # the one that wins counts
        self.lib.move('One', -1)
        self.assertEqual(self.sizes().get('Tex/a.bntx'), 1300)
        self.lib.turn('One', False)
        again = self.library()
        self.assertEqual([(m.name, m.on) for m in again.mods], [('One', False), ('Two', True)])
        self.assertEqual(again.warnings()['Two'], [])
        with open(os.path.join(self.dir, 'mods', 'mods.txt')) as f:
            self.assertEqual(f.read(), '-One\n+Two\n')
        again.remove('Two')
        self.assertEqual(sorted(os.listdir(os.path.join(self.dir, 'mods'))), ['One', 'mods.txt'])
        self.assertTrue(a.romfs and b.romfs)

    def refused(self, path, words):
        with self.assertRaises(modlib.ModError) as e:
            self.lib.add(path)
        self.assertIn(words, str(e.exception))
        left = [n for n in os.listdir(os.path.join(self.dir, 'mods')) if n != 'mods.txt']
        self.assertEqual(left, [])

    def test_what_is_refused(self):
        self.refused(self.zip('page.zip', **{'index.html': b'<html>'}), 'not a mod')
        self.refused(self.zip('code.zip', **{'exefs__main': b'NSO0'}), 'own program')
        self.refused(self.zip('tool.zip', **{'icon.png': b'x', 'run.exe': b'x'}), 'not a mod')
        self.refused(write(os.path.join(self.dir, 'x.txt')), 'Choose a mod')
        self.refused(self.zip('bad.zip', **{'romfs__Tex__a.bntx.zs': b'not zstd'}), 'damaged')
        self.refused(self.zip('part.zip', **{'P__part.json': json.dumps({'name': 'P', 'source': 'Ear02', 'model': {'ModelUnit': '../../../etc/passwd'}})}), 'lacks a file')

    def test_a_mod_stays_in_its_folder(self):
        self.lib.add(self.zip('e.zip', **{'romfs__x.bin': b'1', '..__..__out.txt': b'bad'}))
        self.assertFalse(os.path.exists(os.path.join(self.dir, 'out.txt')) or os.path.exists(os.path.join(os.path.dirname(self.dir), 'out.txt')))
        src = os.path.join(self.dir, 'linked')
        write(os.path.join(src, 'romfs', 'y.bin'))
        if hasattr(os, 'symlink') and os.name != 'nt':
            os.symlink('/etc/passwd', os.path.join(src, 'romfs', 'z.bin'))
        self.assertEqual(list(self.lib.add(src).overlay()), ['y.bin'])
        self.assertTrue(os.path.exists(os.path.join(src, 'romfs', 'y.bin')))   # (the player's own folder is only copied)

    def test_a_loaded_plugin_is_never_written_over(self):
        """A game that runs has plugin.so loaded from this very file: written over in place, its code and data change under it (a crash)."""
        mod, src = os.path.join(self.dir, 'mods', 'sizes'), os.path.join(self.dir, 'build', 'work', 'code_mods', 'x', modlib.PLUGIN)
        write(os.path.join(mod, modlib.MADE), b'{"code": "x"}')
        write(src, b'first build')
        self.library().refresh()
        plugin = os.path.join(mod, modlib.PLUGIN)
        before = os.stat(plugin)
        with open(plugin, 'rb') as loaded:                # what a running game holds
            self.library().refresh()
            self.assertEqual((os.stat(plugin).st_ino, os.stat(plugin).st_mtime_ns), (before.st_ino, before.st_mtime_ns))      # the same: left alone
            write(src, b'second')
            if os.name != 'nt':                           # (Windows does not let a loaded file go)
                self.library().refresh()
                self.assertEqual(loaded.read(), b'first build')
                with open(plugin, 'rb') as f:
                    self.assertEqual(f.read(), b'second')
        self.assertEqual(sorted(os.listdir(mod)), sorted([modlib.MADE, modlib.PLUGIN]))

    def test_shared_things(self):
        m = self.lib.add(write(os.path.join(self.dir, 'Some_One.ltd')))
        self.assertTrue(m.island)
        self.assertEqual(modlib.items_of(m), [{'file': 'Some_One.ltd', 'mii': True, 'name': 'Some One'}])
        self.assertTrue(self.lib.add(self.zip('pics.zip', **{'a.png': b'x', 'Readme.txt': b'x'})).island)


class Islands(unittest.TestCase):
    """A save made here: the tables and values the importer touches, nothing of the game's"""
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        I = islandsave
        player, mii = {}, {}
        for k in (I.FOOD, I.CLOTH, I.GOODS):
            n = k.slots + 1
            for h in k.fields + [k.source, k.number]:
                player[h] = (n, b'\0' * 4)
            player[k.state] = (n, struct.pack('<I', I.OFF))
            for h, size in zip(k.names, k.sizes):
                player[h] = (n, b'\0' * size)
        player[I.GOODS.vector] = (100, b'\0' * 12)
        for h in I.PAINT_FIELDS:
            player[h] = (70, b'\0' * 4)
        for h in I.DETAILS + [I.LEVEL]:
            mii[h] = (70, b'\0' * 4)
        mii[I.PAINT], mii[I.NAME], mii[I.CALL] = (70, b'\xff' * 4), (70, b'\0' * 64), (70, b'\0' * 128)
        mii[I.LOOK], mii[I.LOVE] = (70, struct.pack('<I', 152) + b'\0' * 152), (210, b'\0' * 4)
        for name, table in (('Player.sav', player), ('Mii.sav', mii)):
            head, body = b'', b''
            start = 0x20 + 8 * len(table)
            for h, (n, one) in table.items():
                head += struct.pack('<II', h, start + len(body))
                body += struct.pack('<I', n) + one * n
            write(os.path.join(self.dir, 'save', name), b'\4\3\2\1' + struct.pack('<II', 1, start) + bytes(20) + head + body)
        i = I.Island(self.dir)
        i.mii.put(I.LOOK, 0, struct.pack('<I', 152) + b'\x11' * 8 + b'\x91' + b'\x11' * 143)
        i.mii.put(I.NAME, 0, I.text('First', 64))
        running, I.game_running = I.game_running, lambda: False
        self.addCleanup(setattr, I, 'game_running', running)
        i.write()

    def mii_file(self, name, look=b'\x22' * 152):
        data = bytes([3, 0, 0, 0]) + struct.pack('<I', 152) + look + struct.pack('<18i', *([3] * 5 + [20] * 5 + [1, 2, 3, 4, 2000, 1, 0, 1]))
        return write(os.path.join(self.dir, name + '.ltd'), data + islandsave.text(name, 64) + bytes(128) + b'\1\0\1')

    def test_a_mii_takes_a_place(self):
        i = islandsave.Island(self.dir)
        self.assertEqual(i.residents(), [(0, 'First')])
        self.assertEqual(i.add(self.mii_file('New'), 0), 'New')
        i.write()
        i = islandsave.Island(self.dir)
        self.assertEqual(i.residents(), [(0, 'New')])
        self.assertEqual(i.look(0)[8] & 0xc0, 0x80)                       # an id the game takes
        self.assertEqual(i.look(0)[16:], b'\x22' * 136)
        self.assertEqual(i.look(1), bytes(152))
        self.assertEqual(i.mii.num(islandsave.DETAILS[0], 0), 3)
        self.assertEqual(islandsave.Save(os.path.join(self.dir, 'save.before_import', 'Mii.sav')).get(islandsave.NAME, 0, 64), islandsave.text('First', 64))

    def test_wrong_files_change_nothing(self):
        before = open(os.path.join(self.dir, 'save', 'Mii.sav'), 'rb').read()
        for bad in (write(os.path.join(self.dir, 'a.ltd'), b'\3' * 500), write(os.path.join(self.dir, 'b.ltdf'), b'\0' * 500), write(os.path.join(self.dir, 'c.ltde'))):
            with self.assertRaises(modlib.ModError):
                islandsave.Island(self.dir).add(bad, 0)
        with self.assertRaises(modlib.ModError):
            islandsave.Island(self.dir).add(self.mii_file('New'), 5)      # nobody lives there
        self.assertEqual(open(os.path.join(self.dir, 'save', 'Mii.sav'), 'rb').read(), before)
        with self.assertRaises(modlib.ModError):
            islandsave.Island(os.path.join(self.dir, 'nothing'))

    def test_not_while_the_game_runs(self):
        islandsave.game_running = lambda: True
        i = islandsave.Island(self.dir)
        i.add(self.mii_file('New'), 0)
        with self.assertRaises(modlib.ModError):
            i.write()
        self.assertEqual(islandsave.Island(self.dir).residents(), [(0, 'First')])

    @unittest.skipUnless(FULL, 'needs zstandard and Pillow')
    def test_a_picture_becomes_a_treasure(self):
        path = os.path.join(self.dir, 'My_Cat.png')
        Image.new('RGBA', (40, 20), (255, 0, 0, 255)).save(path)
        i = islandsave.Island(self.dir)
        self.assertEqual(i.add(path), 'My Cat')
        i.write()
        i = islandsave.Island(self.dir)
        self.assertTrue(i.has(islandsave.GOODS, 'My Cat'))
        with self.assertRaises(modlib.ModError):
            i.add(path)
        sizes = []
        for end in ('.canvas.zs', '.ugctex.zs', '_Thumb.ugctex.zs'):
            with open(os.path.join(self.dir, 'save', 'Ugc', 'UgcGoods000' + end), 'rb') as f:
                sizes.append(len(nx.unzs(f.read())))
        self.assertEqual(sizes, [262144, 131072, 65536])


class Remade(unittest.TestCase):
    def test_files_the_game_never_read_are_left_out(self):
        """SizeMod's camera file lies where the game does not look; put in its place it stood the camera outside the room"""
        import hashlib
        code, places = 'size_by_height', {'Main.bgyml': 'Cam/Main.bgyml'}
        with tempfile.TemporaryDirectory() as tmp:
            build, mod = os.path.join(tmp, 'build'), os.path.join(tmp, 'mod')
            write(os.path.join(build, 'work', 'code_mods', code, modlib.PLUGIN), b'new')
            write(os.path.join(mod, 'exefs', 'main'), b'program')
            write(os.path.join(mod, 'romfs', 'Main.bgyml'))
            write(os.path.join(mod, 'romfs', 'Other.bin'))
            old, modlib.REMADE = modlib.REMADE, {hashlib.sha256(b'program').hexdigest(): (code, places)}
            try:
                lib = modlib.Library(build=build, root=os.path.join(tmp, 'mods'))
                self.assertTrue(lib.prepare(mod))
                self.assertEqual(sorted(os.listdir(os.path.join(mod, 'romfs'))), ['Other.bin'])
                moved = write(os.path.join(mod, 'romfs', 'Cam', 'Main.bgyml'))      # as an older version left it
                write(os.path.join(mod, modlib.PLUGIN), b'old')
                lib.take_code(mod)
                self.assertFalse(os.path.exists(moved))
                with open(os.path.join(mod, modlib.PLUGIN), 'rb') as f:
                    self.assertEqual(f.read(), b'new')
            finally:
                modlib.REMADE = old


class Points(unittest.TestCase):
    def test_the_lists_are_the_same(self):
        """tools/lifter/mod_points.py (the build) and tomo.c (what a plugin may ask for)"""
        sys.path.insert(0, os.path.join(REPO, 'tools', 'lifter'))
        import mod_points
        import re
        with open(os.path.join(REPO, 'runtime', 'tomo.c'), encoding='utf-8') as f:
            text = f.read().split('k_mod_points[][2]')[1].split('};')[0]
        self.assertEqual([int(x, 16) for x in re.findall(r'0x([0-9a-f]+)ull', text)], [a for p in mod_points.POINTS for a in p])


if __name__ == '__main__':
    unittest.main()
