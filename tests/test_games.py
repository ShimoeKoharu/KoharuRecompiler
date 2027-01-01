"""scripts/games.py and what depends on the game chosen: folders, files of another game, commands, a program folder that was moved."""
import json
import os
import subprocess
import sys
import tempfile
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'scripts'))
import games  # noqa: E402
import installer_core as core  # noqa: E402
import setup  # noqa: E402

NEW = [g for g in games.GAMES if g.id != games.DEFAULT]


class Games(unittest.TestCase):
    def test_tomodachi_life_keeps_its_folders(self):
        g = games.get('tomodachi')
        self.assertEqual(g.build_dir(True), os.path.join(REPO, 'build-linux'))
        self.assertTrue(g.data_dir().endswith('/tomodachi-recomp'))
        self.assertEqual(g.app_id(), 'tomodachi-recomp')

    def test_no_two_games_share_anything(self):
        for what in (lambda g: g.id, lambda g: g.base_id, lambda g: g.build_dir(True), lambda g: g.build_dir(False), lambda g: g.data_dir(), lambda g: g.app_id()):
            self.assertEqual(len({what(g) for g in games.GAMES}), len(games.GAMES))
        sizes = [s for g in games.GAMES for s in g.builds]
        self.assertEqual(len(set(sizes)), len(sizes))      # the size of the code says which game and version a dump is

    def test_title_ids(self):
        for g in games.GAMES:
            self.assertIs(games.of_title(g.base_id), g)
            self.assertIs(games.of_title(g.base_id + 0x800), g)
            self.assertEqual((g.kind(g.base_id), g.kind(g.update_id), g.kind(1)), ('base', 'update', 'other'))
        self.assertIsNone(games.of_title(0x0100000000010000))

    def test_builds_are_never_committed(self):
        for g in games.GAMES:
            r = subprocess.run(['git', '-C', REPO, 'check-ignore', '-q', os.path.join(g.build_dir(True), 'state.json')])
            if r.returncode != 128:            # (128: not a git checkout)
                self.assertEqual(r.returncode, 0, g.id)

    def test_shell_scripts_can_ask(self):
        r = subprocess.run([sys.executable, os.path.join(REPO, 'scripts', 'games.py'), '--field', 'miitopia', 'build'], capture_output=True, text=True)
        self.assertEqual(r.stdout.strip(), games.get('miitopia').build_dir())
        r = subprocess.run([sys.executable, os.path.join(REPO, 'scripts', 'games.py'), '--field', 'nothing', 'build'], capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0)


class Choice(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name

    def make(self, name):
        path = os.path.join(self.dir, name)
        open(path, 'w').close()
        return path

    def file(self, g, kind='base'):
        return self.make('%s [%016X][v0].nsp' % (g.id, g.base_id if kind == 'base' else g.update_id))

    def problem(self, g, game, update=''):
        return core.problem(core.Choice(game=game, update=update, keys=self.make('prod.keys'), title=g.id))

    def test_each_game_takes_its_own_files(self):
        for g in games.GAMES:
            self.assertIsNone(self.problem(g, self.file(g), self.file(g, 'update')), g.id)

    def test_a_file_of_another_game_is_named(self):
        field, text = self.problem(games.get('tomodachi'), self.file(games.get('miitopia')))
        self.assertEqual(field, 'game')
        self.assertIn('Miitopia', text)
        g = games.get('sm3dw')
        self.assertEqual(self.problem(g, self.file(g), self.file(games.get('smrpg'), 'update'))[0], 'update')

    def test_game_and_update_mixed_up(self):
        g = games.get('tomodachi')
        self.assertEqual(self.problem(g, self.file(g, 'update'))[0], 'game')
        self.assertEqual(self.problem(g, self.file(g), self.make('copy [%016X].nsp' % g.base_id))[0], 'update')

    def test_the_update_is_asked_for_where_only_it_is_known(self):
        self.assertIsNone(self.problem(games.get('tomodachi'), self.file(games.get('tomodachi'))))
        for g in NEW:
            self.assertEqual(self.problem(g, self.file(g))[0], 'update', g.id)

    def test_commands_name_the_game(self):
        c = core.Choice(game='a.nsp', update='b.nsp', keys='k', title='miitopia')
        self.assertIn('--game=miitopia', core.command(c, linux=True)[0])
        cmd = core.command(c, linux=False)[0]
        self.assertEqual(cmd[cmd.index('--game') + 1], 'miitopia')
        self.assertEqual(core.play_command(True, games.get('miitopia'))[1:], ['--game', 'miitopia'])
        for linux in (True, False):            # Tomodachi Life's command lines are as they were
            self.assertFalse([x for x in core.command(core.Choice(game='a.xci', keys='k'), linux=linux)[0] if x.startswith('--game')])


class Moved(unittest.TestCase):
    def test_a_finished_build_survives_moving_the_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = os.path.join(tmp, 'new place', 'prog', 'build-linux')
            os.makedirs(os.path.join(build, 'dump-1', 'romfs'))
            old = '/gone/old place/prog/build-linux'
            state = {'dump': {'romfs': old + '/dump-1/romfs', 'exefs': old + '/dump-1/exefs'}, 'sdk_roots': '/gone/%s/tools/lifter/sdklift_roots.txt' % os.path.basename(REPO),
                     'tools': {'clang': sys.executable, 'glslang_libs': ['-lglslang']}, 'done': {'link': {'secs': 1}}}
            new, moved = setup.moved_state(json.loads(json.dumps(state)), build)
            self.assertTrue(moved)
            self.assertEqual(new['dump']['romfs'], os.path.join(build, 'dump-1', 'romfs'))
            self.assertEqual(new['dump']['exefs'], state['dump']['exefs'])          # not there either: left as it was
            self.assertEqual(new['sdk_roots'], os.path.join(REPO, 'tools', 'lifter', 'sdklift_roots.txt'))
            self.assertEqual((new['tools'], new['done']), (state['tools'], state['done']))
            self.assertEqual(setup.moved_state(new, build), (new, False))


if __name__ == '__main__':
    unittest.main()
