#!/usr/bin/env python3
"""What the installer window (installer_gui.py) does, without the window: checks the chosen files, starts the install of this
system (Linux: scripts/linux/install.sh; Windows: scripts/install.py) and reads how far it is from its output.
Only the Python standard library: the window opens before anything is installed."""
import codecs
import json
import os
import queue
import re
import shutil
import signal
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import games  # noqa: E402
import update  # noqa: E402

LINUX = sys.platform.startswith('linux')
GAME_TYPES = ('.xci', '.nsp', '.nsz')
NEED_PACKAGES = 'system packages to install: '            # install_deps.sh prints it before it asks for the password
STAGES = ['Check this PC', 'Unpack the game', 'Translate the game\'s code', 'Build the game', 'Finishing touches']
# step -> (stage, share of the whole time); in the order they run. Linux prints setup.py's steps, Windows install.py's events.
STEPS = {'precheck': (0, 1), 'packages': (0, 1), 'inputs': (0, 1), 'dump': (1, 5), 'tools': (2, 1), 'media': (2, 1),
         'deps': (2, 1), 'stage': (2, 1), 'convert': (2, 1), 'tables': (2, 1), 'lift': (2, 3), 'sdk': (2, 1),
         'compile': (3, 76), 'link': (3, 2), 'prepare': (4, 5), 'shortcuts': (4, 1)}
ORDER = list(STEPS)


class Choice:
    """What was chosen in the window. title: which game (games.py); game: the file of it."""
    def __init__(self, kind='file', game='', update='', keys='', folder='', light=False, shortcut=True, title=games.DEFAULT):
        self.g = games.get(title)
        self.kind, self.game, self.update, self.keys, self.folder = kind, game.strip(), update.strip(), keys.strip(), folder.strip()
        self.light, self.shortcut = light, shortcut


def build_dir(linux=LINUX, g=None):
    return (g or games.get()).build_dir(linux)


def is_built(linux=LINUX, g=None):
    work = os.path.join(build_dir(linux, g), 'work')
    names = ('tomodachi_native', 'tomodachi_game.so') if linux else ('tomodachi_native.exe',)
    return all(os.path.exists(os.path.join(work, n)) for n in names)


def default_keys():
    path = os.path.join(os.path.expanduser('~'), '.switch', 'prod.keys')
    return path if os.path.isfile(path) else ''


def keys_near(game):
    """A prod.keys beside the game file, or in a folder beside its folder (Game/, Update/, Keys/); '' when none or several."""
    here = os.path.dirname(os.path.abspath(game))
    up = os.path.dirname(here)
    try:
        folders = [here] + ([e.path for e in os.scandir(up) if e.is_dir()] if up != os.path.expanduser('~') and os.path.dirname(up) != up else [])
    except OSError:
        folders = [here]
    found = {os.path.realpath(p): p for p in (os.path.join(f, 'prod.keys') for f in folders) if os.path.isfile(p)}
    return next(iter(found.values())) if len(found) == 1 else ''


def free_gb(path=None):
    path = path or build_dir()
    while not os.path.isdir(path) and os.path.dirname(path) != path:
        path = os.path.dirname(path)
    return shutil.disk_usage(path).free / 1e9


def tidy_folder(path):
    """The exefs or romfs folder itself was chosen: the folder that holds both."""
    up = os.path.dirname(os.path.abspath(path)) if path else ''
    both = all(os.path.isdir(os.path.join(up, n)) for n in ('exefs', 'romfs')) if up else False
    return up if both and os.path.basename(os.path.abspath(path)).lower() in ('exefs', 'romfs') else path


def problem(c):
    """None when the install can start, else (field, what to do)."""
    if c.kind == 'folder':
        if not c.folder:
            return 'folder', 'Choose your unpacked game folder.'
        if not all(os.path.isdir(os.path.join(c.folder, n)) for n in ('exefs', 'romfs')):
            return 'folder', 'That folder needs an exefs folder and a romfs folder inside it.'
        return None
    if not c.game:
        return 'game', 'Choose your game file first.'
    for field, path, name in (('game', c.game, 'game'), ('update', c.update, 'update')):
        if not path:
            continue
        if not os.path.isfile(path):
            return field, 'The %s file can\'t be found. Choose it again.' % name
        if not path.lower().endswith(GAME_TYPES):
            return field, 'The %s file should end in .xci, .nsp or .nsz.' % name
    for field, path in (('game', c.game), ('update', c.update)):         # files named the usual way say which game they are
        for t in re.findall(r'\[(0[0-9A-Fa-f]{15})\]', os.path.basename(path)):
            other = games.of_title(int(t, 16))
            if other and other is not c.g:
                return field, 'That file is %s, not %s. Go back to Game and choose it there.' % (other.name, c.g.name)
            if other and field == 'game' and int(t, 16) == c.g.update_id:
                return field, 'That file is the update. Choose the game itself here, and the update below.'
            if other and field == 'update' and int(t, 16) == c.g.base_id:
                return field, 'That file is the game itself. Choose it above, and its update here.'
    if not c.update and '1.0.0' not in c.g.builds.values():
        return 'update', '%s needs its %s update as well. Choose the update file.' % (c.g.short, c.g.update)
    if c.update and os.path.samefile(c.game, c.update):
        return 'update', 'The game and the update are the same file. Leave the update empty if you don\'t have it.'
    if not c.keys:
        return 'keys', 'Choose your prod.keys file. It unlocks your game file, and stays on this PC.'
    if not os.path.isfile(c.keys):
        return 'keys', 'The keys file can\'t be found. Choose it again.'
    return None


def command(c, linux=LINUX, cpus=None):
    """-> (command, what to add to its environment)"""
    jobs = max(1, (cpus or os.cpu_count() or 4) // 2) if c.light else None
    env = {'PYTHONUNBUFFERED': '1', 'PYTHONIOENCODING': 'utf-8'}
    if linux:
        cmd = [os.path.join(HERE, 'linux', 'install.sh')]
        cmd += [c.folder] if c.kind == 'folder' else [c.game] + ([c.update] if c.update else [])
        cmd += ['--yes'] + ([] if c.g.id == games.DEFAULT else ['--game=' + c.g.id]) + (['--jobs=%d' % jobs] if jobs else []) + ([] if c.shortcut else ['--no-menu-entry'])
        if shutil.which('pkexec'):
            env['TOMO_SUDO'] = 'pkexec'                    # the desktop's own password window: there is no terminal to ask in
        if c.kind != 'folder':
            env['SSBU_PROD_KEYS'] = c.keys
        return cmd, env
    py = sys.executable
    if os.path.basename(py).lower() == 'pythonw.exe':
        py = os.path.join(os.path.dirname(py), 'python.exe')
    # --no-self-update: this copy's own changes stay
    cmd = [py, '-u', os.path.join(HERE, 'install.py'), '--no-gui', '--progress-json', '--no-self-update']
    cmd += [] if c.g.id == games.DEFAULT else ['--game', c.g.id]
    cmd += ['--dump', c.folder] if c.kind == 'folder' else ['--base', c.game] + (['--update', c.update] if c.update else []) + ['--keys', c.keys]
    return cmd + (['--jobs', str(jobs)] if jobs else []) + ([] if c.shortcut else ['--no-shortcuts']), env


def finish_choice(g):
    """What to build again after an update: the game files this game was made from the last time. None: they are gone."""
    dump = update.dump_of(g)
    return Choice('folder', folder=dump, shortcut=False, title=g.id) if dump else None


def finish_command(g):
    return command(finish_choice(g))


def to_finish():
    """The games an update left with steps to repeat."""
    return [g for g in games.GAMES if is_built(g=g) and update.unfinished(g) and update.dump_of(g)]


class Update(threading.Thread):
    """A look for a new version, or (with a release) its installation, beside the window. .done: it has finished, with
    .release (the newer version or None) or .error; .said: what it is doing."""
    def __init__(self, release=None):
        super().__init__(daemon=True)
        self.release, self.installing, self.said, self.error, self.done = release, release is not None, '', '', False
        self.start()

    def run(self):
        try:
            if self.installing:
                update.install(self.release, self.say)
            else:
                self.release = update.look()
        except update.Problem as e:
            self.error = str(e)
        except Exception as e:                             # noqa: BLE001: the window goes on and shows it
            self.error = 'Something unexpected went wrong: %s: %s' % (type(e).__name__, e)
        self.done = True

    def say(self, s):
        self.said = s


def restart(*args):
    """The window again, with its new files"""
    subprocess.Popen([sys.executable, os.path.join(HERE, 'installer_gui.py'), *args], cwd=REPO, stdin=subprocess.DEVNULL,
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **({} if os.name == 'nt' else {'start_new_session': True}))


def folder_shortcut():
    """Linux: KoharuRecompiler.desktop in this folder, so the file manager shows the installer with its picture too.
    Windows: the games' shortcuts are put right after a move."""
    if LINUX:
        try:
            subprocess.run([os.path.join(HERE, 'linux', 'shortcut.sh'), os.path.join(REPO, 'KoharuRecompiler.desktop'), 'KoharuRecompiler',
                            'Build your games for this PC from your own game files', os.path.join(REPO, 'KoharuRecompiler.sh'),
                            os.path.join(REPO, 'assets', 'builder', '256.png')], capture_output=True, timeout=10)
        except (OSError, subprocess.SubprocessError):      # a folder that cannot be written to: only the picture is missing
            pass
    else:
        try:
            import shortcuts
            shortcuts.moved()                              # the folder was moved: the games' shortcuts follow (Linux: KoharuRecompiler.sh)
        except (OSError, subprocess.SubprocessError):
            pass


def tool_python(linux=LINUX):
    """The Python the build made, with what the mod tools need (this window runs on the system's)."""
    return os.path.join(REPO, 'deps', 'venv', 'bin', 'python') if linux else next(
        (p for p in (os.path.join(REPO, 'deps', 'python', 'python.exe'), os.path.join(REPO, 'deps', 'venv', 'Scripts', 'python.exe')) if os.path.isfile(p)), sys.executable)


class Mods(threading.Thread):
    """One call of the mod library (modlib.py --json), beside the window. .answer: its answer, or None while it works."""
    def __init__(self, *args):
        super().__init__(daemon=True)
        self.args, self.answer = args, None
        self.start()

    def run(self):
        try:
            r = subprocess.run([tool_python(), os.path.join(HERE, 'modlib.py'), '--json', *self.args], stdin=subprocess.DEVNULL, capture_output=True,
                               encoding='utf-8', errors='replace', env=dict(os.environ, PYTHONIOENCODING='utf-8'),
                               creationflags=0 if LINUX else 0x08000000)
            self.answer = json.loads(r.stdout.splitlines()[-1])
        except (OSError, ValueError, IndexError):
            self.answer = {'note': '', 'error': 'The mod tools did not start. Press Build again, then try once more.', 'mods': None, 'residents': []}


def play_command(linux=LINUX, g=None):
    cmd = [os.path.join(REPO, 'play.sh')] if linux else [sys.executable, os.path.join(HERE, 'run.py')]
    return cmd + ([] if (g or games.get()).id == games.DEFAULT else ['--game', g.id])


def compiled(build=None):
    """(finished, all) of the game's code files, counted on the disk: the compiler prints nothing until its end."""
    work = os.path.join(build or build_dir(), 'work')
    try:
        src = {e.name[:-2]: e.stat().st_mtime for e in os.scandir(os.path.join(work, 'gen_eh_o2')) if e.name.endswith('.c')}
        obj = {e.name[:-4]: e.stat().st_mtime for e in os.scandir(os.path.join(work, 'obj_eh_o1')) if e.name.endswith('.obj')}
    except OSError:
        return 0, 0
    return sum(1 for n, t in src.items() if obj.get(n, 0) >= t), len(src)


class Lines:
    """Bytes of a program's output -> whole lines; a carriage return (a progress counter) ends a line too."""
    def __init__(self):
        self.dec, self.buf = codecs.getincrementaldecoder('utf-8')('replace'), ''

    def feed(self, data):
        parts = re.split(r'[\r\n]', self.buf + self.dec.decode(data))
        self.buf = parts.pop()
        return [t for t in (self.clean(p) for p in parts) if t]

    def rest(self):
        t, self.buf = self.clean(self.buf), ''
        return [t] if t else []

    @staticmethod
    def clean(s):
        return re.sub(r'\x1b\[[0-9;]*[A-Za-z]', '', s).rstrip()


class Progress:
    """How far the install is, from the lines it prints. It never goes back."""
    def __init__(self):
        self.i, self.done_part, self.finished = 0, 0.0, False
        self.error, self.action, self.tail = None, '', []

    @property
    def step(self):
        return ORDER[self.i]

    @property
    def stage(self):
        return len(STAGES) if self.finished else STEPS[self.step][0]

    def go(self, step):
        i = ORDER.index(step) if step in STEPS else -1
        if i > self.i:
            self.i, self.done_part = i, 0.0

    def part(self, x):
        self.done_part = max(self.done_part, min(1.0, x))

    def finish(self):
        self.finished = True

    def fraction(self):
        if self.finished:
            return 1.0
        total = sum(w for _, w in STEPS.values())
        return (sum(STEPS[s][1] for s in ORDER[:self.i]) + STEPS[self.step][1] * self.done_part) / total

    def line(self, s):
        s = Lines.clean(s)
        if s.startswith('##ssbu '):
            try:
                ev = json.loads(s[7:])
            except ValueError:
                return
            if ev.get('ev') == 'step' and ev.get('state') == 'start':
                self.go(ev.get('id'))
            elif ev.get('ev') == 'progress' and ev.get('id') == self.step and ev.get('total'):
                self.part(ev.get('done', 0) / ev['total'])
            elif ev.get('ev') == 'error':
                self.error = ' '.join(t for t in (ev.get('msg'), ev.get('hint')) if t)
                self.action = ev.get('action') or ''
            return
        m = re.match(r'(\d+(?:\.\d+)?)%  ', s)
        if m:
            if self.step == 'dump':
                self.part(float(m.group(1)) / 100)
            return
        self.tail = (self.tail + [s])[-30:]
        if re.match(r'(base|update) +\w+ +program NCA|Game files already unpacked', s):
            self.go('dump')
        m = re.match(r'\[\d+/\d+\] (\w+)', s)
        if m:
            self.go(m.group(1))

    def reason(self, code):
        """Why it stopped, in words for the window."""
        text = '\n'.join(self.tail)
        if self.error:
            return self.error
        if NEED_PACKAGES in text and code in (126, 127):
            return 'A few system packages are needed, and your password was not accepted or the question was closed. Try again.'
        m = re.search(r'^FAILED at step \w+: (.*)', text, re.M)
        if m:
            return m.group(1).strip()
        last = self.tail[-1] if self.tail else ''
        if 'Traceback' in text or not last or last.startswith(('[', '==>', ' ')):
            return 'Something unexpected went wrong. The details below say what happened.'
        return re.sub(r'(?:[A-Za-z]:\\|/)[^:\n]*[\\/]([^\\/:\n]+\.\w+)(?=:| )', r'\1', last)      # a file's name is enough


def children(pid):
    """The processes pid started (Linux)."""
    out = []
    for name in os.listdir('/proc'):
        if name.isdigit():
            try:
                with open('/proc/%s/stat' % name) as f:
                    if int(f.read().rpartition(')')[2].split()[1]) == pid:
                        out.append(int(name))
            except (OSError, ValueError, IndexError):      # it ended meanwhile
                pass
    return out


def send(pid, sig):
    try:
        os.kill(pid, sig)
    except (ProcessLookupError, PermissionError):          # ended already; the package manager runs as root and finishes by itself
        pass


class Run:
    """The running install: its output is read in the background; poll() hands over what came."""
    def __init__(self, cmd, env):
        extra = {'start_new_session': True} if os.name != 'nt' else {'creationflags': getattr(subprocess, 'CREATE_NO_WINDOW', 0)}
        self.p = subprocess.Popen(cmd, cwd=REPO, env=dict(os.environ, **env), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, **extra)
        self.q, self.t0, self.stopped = queue.Queue(), time.time(), False
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        lines = Lines()
        while True:
            data = os.read(self.p.stdout.fileno(), 65536)
            if not data:
                break
            for l in lines.feed(data):
                self.q.put(('line', l))
        for l in lines.rest():
            self.q.put(('line', l))
        self.q.put(('end', self.p.wait()))

    def poll(self, wait=0):
        out = []
        try:
            out.append(self.q.get(timeout=wait) if wait else self.q.get_nowait())
            while True:
                out.append(self.q.get_nowait())
        except queue.Empty:
            return out

    def stop(self):
        """Ends the install and everything it started. What is finished is kept."""
        self.stopped = True
        if self.p.poll() is not None:
            return
        if os.name == 'nt':
            subprocess.run(['taskkill', '/F', '/T', '/PID', str(self.p.pid)], capture_output=True)
        else:
            # the compilers run in sessions of their own: everything below the install is frozen first (so nothing new starts),
            # then ended. Half-written files are made again by the next run.
            tree = [self.p.pid]
            for pid in tree:                   # grows while it is walked
                send(pid, signal.SIGSTOP)
                tree += [c for c in children(pid) if c not in tree]
            for pid in tree:
                send(pid, signal.SIGKILL)
