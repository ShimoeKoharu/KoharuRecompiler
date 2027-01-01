"""scripts/update.py: which release is offered, and what an update writes, keeps and deletes. No network."""
import hashlib
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts'))
import games  # noqa: E402
import installer_core as core  # noqa: E402
import update  # noqa: E402


def release(tag, assets=(), body=''):
    return update.Release({'tag_name': tag, 'assets': list(assets), 'body': body, 'published_at': '2027-01-01T00:00:00Z'})


def zipped(files, top='KoharuRecompiler/'):
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w') as z:
        for n, t in files.items():
            i = zipfile.ZipInfo(top + n)
            i.external_attr = (0o755 if n.endswith('.sh') else 0o644) << 16
            z.writestr(i, t)
    return b.getvalue()


class Folder(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.d)
        p = mock.patch.object(games.Game, 'build_dir', lambda g, linux=True: os.path.join(self.d, 'build-' + g.id))
        p.start()
        self.addCleanup(p.stop)

    def write(self, rel, text):
        p = os.path.join(self.d, *rel.split('/'))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'w') as f:
            f.write(text)

    def read(self, rel):
        try:
            with open(os.path.join(self.d, *rel.split('/'))) as f:
                return f.read()
        except OSError:
            return None


class Versions(unittest.TestCase):
    def test_order(self):
        v = ['v1.0.3-beta.2', 'v1.0.3-beta.10', '1.0.3', 'v1.0.4', 'v1.1.0-beta.1', 'v1.1', 'v1.10.0']
        self.assertEqual(sorted(reversed(v), key=update.order), v)
        for bad in ('', 'nightly', 'v1.0.0; rm', '1.0-rc1'):
            self.assertIsNone(update.order(bad))

    def test_offer(self):
        r = [release(t) for t in ('v1.0.3-beta.2', 'v1.1.0-beta.1', 'v1.0.4', 'nightly')]
        tag = lambda mine: getattr(update.newest(mine, r), 'tag', None)
        self.assertEqual(tag('1.0.3-beta.2'), 'v1.1.0-beta.1')          # a beta copy: betas too
        self.assertEqual(tag('1.0.3'), 'v1.0.4')                       # any other: only releases
        self.assertIsNone(tag('1.1.0-beta.1'))
        self.assertIsNone(tag('1.0.4'))

    def test_notes(self):
        r = release('v1.1.0-beta.1', body='## New\n- **A** [page](https://x)\n* b\n\n**Windows** unpack the zip')
        self.assertEqual(r.what_changed(), 'New\n•  A page\n•  b')
        self.assertEqual(r.name, '1.1.0 beta 1')

    def test_this_copy(self):
        self.assertIsNotNone(update.order(update.current()))


class Zip(Folder):
    NEW = {'version.txt': '1.1.0-beta.1\n', 'scripts/setup.py': 'new', 'runtime/a.c': 'new', 'play.sh': 'new', 'README.md': 'same',
           'deps/tomodachi-runtime-local.zip': 'runtime 2', 'mods/evil.txt': 'x', 'build/work/x': 'x', 'userdata/save': 'x', 'config/graphics.ini': 'x'}

    def setUp(self):
        super().setUp()
        for n, t in {'version.txt': '1.0.3-beta.2\n', 'scripts/setup.py': 'old', 'runtime/a.c': 'mine', 'README.md': 'same', 'gone.py': 'old', 'gone_mine.py': 'mine',
                     'deps/tomodachi-runtime-local.zip': 'runtime 1', 'mods/my.txt': 'mine', 'config/graphics.ini': 'mine', 'own.txt': 'mine'}.items():
            self.write(n, t)
        sha = lambda t: hashlib.sha256(t.encode()).hexdigest()
        update.write_list({'scripts/setup.py': sha('old'), 'runtime/a.c': sha('old'), 'gone.py': sha('old'), 'gone_mine.py': sha('old'), 'mods/my.txt': sha('mine'), '../out.txt': sha('mine')}, self.d)

    def install(self, files=None, windows=True, digest=None, data=None):
        data = data or zipped(files or self.NEW)
        r = release('v1.1.0-beta.1', [{'name': 'KoharuRecompiler-Windows-1.1.0-beta.1.zip', 'browser_download_url': 'https://x/z', 'size': len(data),
                                       'digest': 'sha256:' + (digest or hashlib.sha256(data).hexdigest())}])
        with mock.patch.object(update, 'get', lambda url, part=None, timeout=0: data):
            return update.install(r, lambda s: None, self.d, windows)

    def test_install(self):
        changed = self.install()
        self.assertEqual(sorted(changed), ['deps/tomodachi-runtime-local.zip', 'gone.py', 'play.sh', 'runtime/a.c', 'scripts/setup.py'])
        self.assertEqual([self.read(n) for n in ('version.txt', 'scripts/setup.py', 'runtime/a.c', 'deps/tomodachi-runtime-local.zip')], ['1.1.0-beta.1\n', 'new', 'new', 'runtime 2'])
        self.assertTrue(os.access(os.path.join(self.d, 'play.sh'), os.X_OK))
        # what is yours, or a build's, is not touched
        self.assertEqual([self.read(n) for n in ('mods/my.txt', 'mods/evil.txt', 'build/work/x', 'userdata/save', 'config/graphics.ini', 'own.txt', 'gone_mine.py')],
                         ['mine', None, None, None, 'mine', 'mine', 'mine'])
        self.assertIsNone(self.read('gone.py'))
        kept = [os.path.join(r, f) for r, _, fs in os.walk(os.path.join(self.d, 'deps', 'update_backup')) for f in fs]
        self.assertEqual([os.path.basename(k) for k in kept], ['a.c'])      # the file edited by hand
        with open(kept[0]) as f:
            self.assertEqual(f.read(), 'mine')
        self.assertEqual(self.install(), [])                                # once more: nothing to do

    def refused(self, **kw):
        before = {n: self.read(n) for n in ('version.txt', 'scripts/setup.py', 'runtime/a.c', 'gone.py')}
        with self.assertRaises(update.Problem) as e:
            self.install(**kw)
        self.assertEqual({n: self.read(n) for n in before}, before)
        return str(e.exception)

    def test_refused(self):
        self.assertIn('not the file', self.refused(digest='0' * 64))
        self.assertIn('damaged', self.refused(data=b'no zip'))
        self.assertIn('not look like', self.refused(files={'README.md': 'x'}))
        for bad in ('../out.txt', 'a/../../out.txt', 'C:/x.txt', 'a\\b.txt'):
            self.assertIn('not allowed', self.refused(files=dict(self.NEW, **{bad: 'x'})), bad)
        self.assertFalse(os.path.exists(os.path.join(os.path.dirname(self.d), 'out.txt')))

    def test_no_windows_download(self):
        with self.assertRaises(update.Problem):
            update.install(release('v1.1.0-beta.1'), lambda s: None, self.d, True)

    def test_builds_are_marked_before_a_file_is_written(self):
        self.write('build-tomodachi/state.json', json.dumps({'done': {s: 1 for s in ['deps'] + update.STEPS}}))
        with mock.patch.object(shutil, 'copyfile', side_effect=OSError('disk full')), self.assertRaises(update.Problem):
            self.install()
        self.assertEqual(self.read('version.txt'), '1.0.3-beta.2\n')        # offered again
        self.assertNotIn('compile', json.loads(self.read('build-tomodachi/state.json'))['done'])


class Builds(Folder):
    def test_first_step(self):
        for names, step in ((['README.md', 'scripts/installer_gui.py', 'tests/x.py'], None), (['runtime/tomo.c'], 'compile'), (['scripts/shader_store.py'], 'prepare'),
                            (['runtime/tomo.c', 'tools/lifter/sdklift_roots.txt'], 'sdk'), (['tools/lifter/recomp_eh.py'], 'tables')):
            self.assertEqual(update.first_step(names), step, names)

    def test_finish(self):
        g = games.get('tomodachi')
        dump = os.path.join(self.d, 'dump')
        for n in ('exefs', 'romfs'):
            os.makedirs(os.path.join(dump, n))
        for n in ('tomodachi_native', 'tomodachi_game.so', 'tomodachi_native.exe'):
            self.write('build-tomodachi/work/' + n, '')
        self.write('build-tomodachi/state.json', json.dumps({'done': {s: 1 for s in update.STEPS}, 'dump': {'romfs': os.path.join(dump, 'romfs')}}))
        self.assertEqual(core.to_finish(), [])
        update.mark_builds(['README.md'])
        self.assertEqual(core.to_finish(), [])
        update.mark_builds(['runtime/tomo.c'])
        self.assertEqual(core.to_finish(), [g])
        self.assertIn('lift', update.state(g)['done'])
        cmd, _ = core.finish_command(g)
        self.assertIn(dump, cmd)
        self.assertIsNone(core.problem(core.finish_choice(g)))
        shutil.rmtree(dump)
        self.assertEqual(core.to_finish(), [])                      # the game files are gone: choose them again


@unittest.skipUnless(shutil.which('git'), 'needs git')
class Git(Folder):
    def git(self, where, *a):
        r = subprocess.run(['git', '-C', where, '-c', 'user.name=t', '-c', 'user.email=t@t', '-c', 'commit.gpgsign=false'] + list(a), capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_git(self):
        src, mine = os.path.join(self.d, 'src'), os.path.join(self.d, 'mine')
        os.makedirs(src)
        self.git(src, 'init', '-q', '-b', 'main')
        self.write('src/runtime/a.c', '1')
        self.git(src, 'add', '.'), self.git(src, 'commit', '-qm', '1')
        self.git(self.d, 'clone', '-q', src, mine)
        self.write('src/runtime/a.c', '2')
        self.git(src, 'commit', '-qam', '2'), self.git(src, 'tag', 'v2')
        self.assertTrue(update.is_git(mine))
        self.write('mine/runtime/a.c', 'edited')
        with self.assertRaises(update.Problem):
            update.by_git('v2', mine, src)
        self.assertEqual(self.read('mine/runtime/a.c'), 'edited')
        self.git(mine, 'checkout', '-q', '.')
        seen = []
        self.assertEqual(update.by_git('v2', mine, src, seen.extend), ['runtime/a.c'])
        self.assertEqual((self.read('mine/runtime/a.c'), seen), ('2', ['runtime/a.c']))
        self.write('mine/own.txt', 'x')
        self.git(mine, 'add', '.'), self.git(mine, 'commit', '-qm', 'own')
        self.write('src/runtime/a.c', '3')
        self.git(src, 'commit', '-qam', '3'), self.git(src, 'tag', 'v3')
        with self.assertRaises(update.Problem):
            update.by_git('v3', mine, src)
        self.assertEqual(self.read('mine/runtime/a.c'), '2')


if __name__ == '__main__':
    unittest.main()
