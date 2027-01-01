#!/usr/bin/env python3
"""The installer window: Game > Game files > Build > Play, and the pages Mods and Updates. Started by ./KoharuRecompiler.sh (Linux) or KoharuRecompiler.cmd (Windows).
What it checks and starts is in installer_core.py; this file is only what you see. Python's standard library alone (tkinter):
it opens before anything is installed. Everything is drawn on one canvas; rounded shapes are small pictures made here,
because tkinter has none."""
import math
import os
import shutil
import struct
import subprocess
import sys
import time
import tkinter as tk
import zlib
from tkinter import filedialog, font as tkfont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import games  # noqa: E402
import installer_core as core  # noqa: E402
import update  # noqa: E402

NAME = 'KoharuRecompiler'
ICON_SIZES = (24, 30, 38, 45, 60, 75, 90, 128, 256)          # assets/builder
BG, CARD, FIELD, HOVER, LINE = '#000000', '#111113', '#19191c', '#242428', '#2b2b30'
WHITE, TEXT, GREY, DIM = '#ffffff', '#ececef', '#a3a3ac', '#7e7e88'
PINK, PINK_HI, ON_PINK, RED = '#ffb0f1', '#ffcdf6', '#1b0b18', '#ff8f8f'
WINGET = ['winget', 'install', '--id', 'Microsoft.VisualStudio.2022.BuildTools', '-e', '--override',
          '--passive --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended']


# ------------------------------------------------------------------------------------------------------ shapes
def rgb(c):
    return tuple(int(c[i:i + 2], 16) for i in (1, 3, 5))


def mix(a, b, t):
    t = min(1.0, max(0.0, t))
    return bytes(round(x + (y - x) * t) for x, y in zip(a, b))


def png(w, h, rows):
    def part(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    return (b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
            part(b'IDAT', zlib.compress(b''.join(b'\0' + r for r in rows), 1)) + part(b'IEND', b''))


def round_rect(w, h, r, fill, border, bg):
    """A smooth rounded rectangle on a flat background."""
    fill, border, bg = rgb(fill), rgb(border or fill), rgb(bg)
    r = min(r, w / 2, h / 2)
    edge = max(1, int(math.ceil(r)))
    def pixel(d):                              # d: how far inside the outline
        return mix(bg, mix(border, fill, d - 0.5), d + 0.5)
    def row(y):
        dy = r - (y + 0.5)
        left = b''.join(pixel(r - math.hypot(r - (x + 0.5), dy) if dy > 0 else x + 0.5) for x in range(edge))
        right = b''.join(left[i:i + 3] for i in range(len(left) - 3, -1, -3))
        mid = pixel(min(y + 0.5, h - y - 0.5))
        return left[:3 * (w // 2)] + mid * (w - 2 * min(edge, w // 2)) + right[-3 * (w // 2):] if w >= 2 * edge else (left + right)[:3 * w]
    top = [row(y) for y in range(edge)]
    return png(w, h, (top + [row(edge)] * max(0, h - 2 * edge) + top[::-1])[:h])


def strokes(size, lines, width, color, bg):
    """Smooth lines with round ends in a size x size square; the points go from 0 to 1."""
    color, bg = rgb(color), rgb(bg)
    segs = [tuple(v * size for v in a + b) for l in lines for a, b in zip(l, l[1:])]
    def dist(x, y):
        best = 1e9
        for ax, ay, bx, by in segs:
            dx, dy = bx - ax, by - ay
            t = max(0.0, min(1.0, ((x - ax) * dx + (y - ay) * dy) / ((dx * dx + dy * dy) or 1)))
            best = min(best, math.hypot(x - ax - t * dx, y - ay - t * dy))
        return best
    return png(size, size, [b''.join(mix(bg, color, width / 2 - dist(x + 0.5, y + 0.5) + 0.5) for x in range(size)) for y in range(size)])


CHECK = [[(0.25, 0.52), (0.43, 0.69), (0.76, 0.34)]]
CROSS = [[(0.32, 0.32), (0.68, 0.68)], [(0.68, 0.32), (0.32, 0.68)]]
CHEVRON = [[(0.4, 0.28), (0.62, 0.5), (0.4, 0.72)]]
UP, DOWN = [[(0.2, 0.64), (0.5, 0.34), (0.8, 0.64)]], [[(0.2, 0.36), (0.5, 0.66), (0.8, 0.36)]]
GIFT = [[(0.12, 0.34), (0.88, 0.34), (0.88, 0.9), (0.12, 0.9), (0.12, 0.34)], [(0.5, 0.34), (0.5, 0.9)], [(0.5, 0.34), (0.28, 0.1)], [(0.5, 0.34), (0.72, 0.1)]]


# ------------------------------------------------------------------------------------------------------ files
def ask_path(root, folder, title, start, types):
    """The desktop's own file window where there is one (tkinter's looks out of place on Linux)."""
    start = start if os.path.exists(start) else os.path.expanduser('~')
    if core.LINUX:
        kde = 'kde' in os.environ.get('XDG_CURRENT_DESKTOP', '').lower()
        for tool in (('kdialog', 'zenity') if kde else ('zenity', 'kdialog')):
            if not shutil.which(tool):
                continue
            if tool == 'kdialog':
                cmd = [tool, '--title', title] + (['--getexistingdirectory', start] if folder else ['--getopenfilename', start, '%s (%s)' % types])
            else:
                cmd = [tool, '--file-selection', '--title=' + title, '--filename=' + (start + '/' if os.path.isdir(start) else start)]
                cmd += ['--directory'] if folder else ['--file-filter=%s | %s' % types]
            p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
            done = tk.BooleanVar(root)
            def wait():
                done.set(True) if p.poll() is not None else root.after(60, wait)
            wait()
            root.wait_variable(done)
            return p.stdout.read().rstrip('\n') if p.returncode == 0 else ''
    where = start if os.path.isdir(start) else os.path.dirname(start)
    if folder:
        return filedialog.askdirectory(parent=root, title=title, initialdir=where)
    return filedialog.askopenfilename(parent=root, title=title, initialdir=where, filetypes=[types, ('All files', '*')])


# ------------------------------------------------------------------------------------------------------ the window
class App:
    def __init__(self, root):
        self.root = root
        root.title(NAME)
        root.configure(bg=BG)
        self.k = max(0.8, min(root.winfo_fpixels('1i') / 96.0, root.winfo_screenheight() * 0.9 / 720, root.winfo_screenwidth() * 0.96 / 880))
        root.geometry('%dx%d' % (self.px(880), self.px(720)))
        root.minsize(self.px(850), self.px(720))
        have = set(tkfont.families(root))
        self.sans = next((f for f in ('Inter', 'Segoe UI', 'Noto Sans', 'Cantarell', 'Ubuntu', 'DejaVu Sans') if f in have), 'TkDefaultFont')
        self.mono = next((f for f in ('JetBrains Mono', 'Cascadia Mono', 'Consolas', 'Noto Sans Mono', 'DejaVu Sans Mono') if f in have), 'TkFixedFont')
        self.fonts, self.pics = {}, {}
        self.cv = tk.Canvas(root, bg=BG, highlightthickness=0, bd=0)
        self.cv.pack(fill='both', expand=True)
        self.var = {n: tk.StringVar(root) for n in ('game', 'update', 'keys', 'folder')}
        self.var['keys'].set(core.default_keys())
        self.entries = {}
        for n, v in self.var.items():
            e = tk.Entry(self.cv, textvariable=v, bg=FIELD, fg=TEXT, insertbackground=PINK, relief='flat', bd=0, highlightthickness=0,
                         selectbackground=PINK, selectforeground=ON_PINK, font=self.font(10))
            e.bind('<FocusIn>', lambda ev, n=n: self.focus_on('field:' + n))
            e.bind('<FocusOut>', lambda ev: self.draw())
            e.bind('<Return>', lambda ev: self.build())
            self.entries[n] = e
            v.trace_add('write', lambda *_: self.typed())
        self.log = tk.Text(self.cv, bg=CARD, fg=GREY, relief='flat', bd=0, highlightthickness=0, font=(self.mono, -self.px(11)), wrap='none',
                           state='disabled', selectbackground=PINK, selectforeground=ON_PINK, cursor='arrow')
        self.news = tk.Text(self.cv, bg=CARD, fg=TEXT, relief='flat', bd=0, highlightthickness=0, font=self.font(10), wrap='word', spacing1=self.px(3),
                            state='disabled', selectbackground=PINK, selectforeground=ON_PINK, cursor='arrow')
        self.kind, self.light, self.shortcut = 'file', False, True
        self.g, self.page = games.get(), 'game'
        self.error = None                      # (field, text)
        self.run, self.prog, self.failed, self.details, self.asking = None, None, '', False, None
        self.count = (0, 0)
        self.mods, self.residents, self.mod_call, self.mod_said, self.open_mod, self.scroll = None, [], None, ('', GREY), None, 0
        self.up = None if os.environ.get('KOHARU_NO_UPDATE_CHECK') == '1' else core.Update()      # the look for a new version
        self.new, self.up_said, self.looked = None, ('', GREY), False            # the newer release, if there is one
        self.hover = self.focus = None
        self.hits, self.order, self.size, self.pending = {}, [], None, False
        self.cv.bind('<Configure>', self.resized)
        self.cv.bind('<Motion>', lambda e: self.point(e.x, e.y))
        self.cv.bind('<Leave>', lambda e: self.point(-1, -1))
        self.cv.bind('<Button-1>', self.click)
        for key, step in (('<Button-4>', -1), ('<Button-5>', 1)):
            self.cv.bind(key, lambda e, s=step: self.wheel(s))
        self.cv.bind('<MouseWheel>', lambda e: self.wheel(-1 if e.delta > 0 else 1))
        for key, step in (('<Tab>', 1), ('<Shift-Tab>', -1), ('<ISO_Left_Tab>', -1)):
            try:
                root.bind_all(key, lambda e, s=step: self.tab(s))
            except tk.TclError:                # Windows has no ISO_Left_Tab
                pass
        for key in ('<Return>', '<space>'):
            self.cv.bind(key, lambda e: self.press(self.focus))
        self.cv.bind('<Escape>', lambda e: self.ask(None))
        root.protocol('WM_DELETE_WINDOW', self.close)
        root.iconphoto(True, *(self.pic('icon', n, self.app_icon) for n in (256, 128, 60, 30)))
        self.tick()

    # -------------------------------------------------------------------------------- drawing tools
    def px(self, v):
        return int(round(v * self.k))

    def font(self, size, bold=False):          # size in points at 96 dpi: 10 = 13 pixels
        key = (size, bold)
        if key not in self.fonts:
            self.fonts[key] = tkfont.Font(self.root, family=self.sans, size=-self.px(size * 4 / 3), weight='bold' if bold else 'normal')
        return self.fonts[key]

    def pic(self, *key):
        if key not in self.pics:
            *args, make = key
            self.pics[key] = tk.PhotoImage(master=self.root, data=make(*args[1:]), format='png')
        return self.pics[key]

    def box(self, x, y, w, h, fill, border=None, r=8, bg=BG):
        self.cv.create_image(self.px(x), self.px(y), anchor='nw',
                             image=self.pic('box', self.px(w), self.px(h), self.px(r), fill, border, bg, round_rect))

    def mark(self, x, y, size, lines, color, bg, width=0.11):
        s = self.px(size)
        self.cv.create_image(self.px(x), self.px(y), anchor='nw',
                             image=self.pic('mark', s, tuple(tuple(l) for l in lines), width * s, color, bg, strokes))

    def app_icon(self, s):
        """assets/BuilderIcon.png in the largest ready-made size that fits (tkinter cannot scale a picture smoothly)."""
        size = max([n for n in ICON_SIZES if n <= s] or ICON_SIZES[:1])
        with open(os.path.join(core.REPO, 'assets', 'builder', '%d.png' % size), 'rb') as f:
            return f.read()

    def text(self, x, y, s, size=10, color=TEXT, bold=False, anchor='nw', width=None):
        kw = {'width': self.px(width)} if width else {}
        return self.cv.create_text(self.px(x), self.px(y), text=s, font=self.font(size, bold), fill=color, anchor=anchor, **kw)

    def wide(self, s, size, bold=False):
        return self.font(size, bold).measure(s) / self.k

    def hit(self, name, x, y, w, h, do):
        self.hits[name] = (self.px(x), self.px(y), self.px(x + w), self.px(y + h), do)
        self.order.append(name)
        return self.hover == name, self.focus == name

    def button(self, name, x, y, w, h, label, do, main=False, size=10, bg=BG):
        over, focus = self.hit(name, x, y, w, h, do)
        if main:
            self.box(x, y, w, h, PINK_HI if over else PINK, WHITE if focus else None, bg=bg)
        else:
            self.box(x, y, w, h, HOVER if over else FIELD, PINK if focus else LINE, bg=bg)
        self.text(x + w / 2, y + h / 2, label, size, ON_PINK if main else TEXT, True, 'center')

    def link(self, name, x, y, label, do, anchor='nw'):
        w = self.wide(label, 10)
        x0 = x - w if anchor == 'ne' else x
        over, focus = self.hit(name, x0 - 4, y - 4, w + 8, 26, do)
        self.text(x0, y, label, 10, PINK if over or focus else GREY)

    def bar(self, x, y, w, h, part, bg=BG):
        self.box(x, y, w, h, LINE, None, h / 2, bg)
        if part > 0:
            self.box(x, y, max(h, w * min(1, part)), h, PINK, None, h / 2, bg)

    # -------------------------------------------------------------------------------- events
    def resized(self, e):
        if self.size != (e.width, e.height):
            self.size = (e.width, e.height)
            self.pics = {k: v for k, v in self.pics.items() if k[0] in ('icon', 'mark')}
            self.draw()

    def find(self, x, y):
        return next((n for n in reversed(self.order) if self.hits[n][0] <= x < self.hits[n][2] and self.hits[n][1] <= y < self.hits[n][3]), None)

    def point(self, x, y):
        n = self.find(x, y)
        if n != self.hover:
            self.hover = n
            self.cv.configure(cursor='xterm' if n and n.startswith('field:') else 'hand2' if n else '')
            self.draw()

    def click(self, e):
        n = self.find(e.x, e.y)
        if not (n and n.startswith('field:')):
            self.focus = None
            self.cv.focus_set()
        self.press(n)

    def press(self, n):
        if n in self.hits:
            self.hits[n][4]()

    def focus_on(self, n):
        if self.focus != n:
            self.focus = n
            self.draw()

    def tab(self, step):
        if self.order:
            i = self.order.index(self.focus) + step if self.focus in self.order else (0 if step > 0 else -1)
            n = self.order[i % len(self.order)]
            if n.startswith('field:'):
                self.entries[n[6:]].focus_set()
                self.entries[n[6:]].icursor('end')
            else:
                self.cv.focus_set()
            self.focus = n
            self.draw()
        return 'break'

    def typed(self):
        self.error = None
        self.draw()

    def set(self, **kw):
        for k, v in kw.items():
            setattr(self, k, v)
        self.draw()

    # -------------------------------------------------------------------------------- what the buttons do
    def choice(self):
        return core.Choice(self.kind, *(self.var[n].get() for n in ('game', 'update', 'keys', 'folder')), light=self.light, shortcut=self.shortcut, title=self.g.id)

    def browse(self, n, title, types):
        near = self.var[n].get() or next((self.var[o].get() for o in ('game', 'update', 'folder') if self.var[o].get()), '')
        if near and not self.var[n].get():
            near = os.path.dirname(near)
        p = ask_path(self.root, types is None, title, near, types)
        if p:
            self.var[n].set(core.tidy_folder(p) if types is None else os.path.normpath(p))
            self.entries[n].xview_moveto(1)
            if n in ('game', 'update') and not self.var['keys'].get():
                self.var['keys'].set(core.keys_near(p))

    def build(self):
        if self.run:
            return
        if self.page == 'files' or not self.failed:
            self.error = core.problem(self.choice())
            if self.error:
                self.page = 'files'
                return self.draw()
        cmd, env = core.command(self.choice())
        self.log.configure(state='normal')
        self.log.delete('1.0', 'end')
        self.log.configure(state='disabled')
        self.prog, self.failed, self.asking, self.count = core.Progress(), '', None, (0, 0)
        self.page = 'build'
        try:
            self.run = core.Run(cmd, env)
        except OSError as e:
            self.failed = 'The install could not be started: %s' % e
        self.draw()

    def ask(self, what):
        if self.asking != what:
            self.set(asking=what)

    def stop(self):
        run, leave = self.run, self.asking == 'close'
        self.asking = None
        if run:
            run.stop()
        if leave:
            return self.root.destroy()
        self.draw()

    def close(self):
        self.ask('close') if self.run else self.root.destroy()

    def play(self):
        try:
            subprocess.Popen(core.play_command(g=self.g), cwd=core.REPO, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                             **({} if os.name == 'nt' else {'start_new_session': True}))
        except OSError as e:
            return self.set(error=('play', 'The game could not be started: %s' % e))
        self.set(error=('play', 'Starting the game …'))
        self.root.after(8000, lambda: self.error and self.error[0] == 'play' and self.set(error=None))

    # the mods: every change goes through scripts/modlib.py, which answers with the whole list
    def mod_do(self, *args, said=''):
        if self.mod_call:
            return
        self.mod_call, self.asking, self.mod_said = core.Mods(*args), None, (said, GREY)
        self.mod_wait()
        self.draw()

    def mod_wait(self):
        a = self.mod_call.answer
        if a is None:
            return self.root.after(40, self.mod_wait)
        self.mod_call = None
        if a['mods'] is not None:
            self.mods, self.residents = a['mods'], a['residents']
        self.mod_said = (a['error'], RED) if a['error'] else (a['note'], GREY)
        self.draw()

    def mod_add(self, folder):
        kinds = ('Mods and shared items', '*.zip *.7z *.rar *.ltd *.ltdf *.ltdc *.ltdg *.png')
        p = ask_path(self.root, folder, 'Choose a mod folder' if folder else 'Choose a mod', os.path.join(os.path.expanduser('~'), 'Downloads'), None if folder else kinds)
        if p:
            self.scroll = 0
            self.mod_do('add', p, said='Adding %s …' % os.path.basename(p))

    def wheel(self, step):
        if self.page == 'mods':
            self.set(scroll=max(0, self.scroll + step))

    def go(self, page):
        self.set(page=page, error=None, open_mod=None, asking=None, scroll=0)
        if page == 'mods':
            self.mod_do('refresh' if self.mods is None else 'list')

    # a new version: looked for when the window opens, installed from the Updates page
    def look(self):
        if not self.up:
            self.up, self.up_said = core.Update(), ('', GREY)
            self.draw()

    def update(self):
        if not self.up and self.new and not self.run:
            self.up, self.up_said = core.Update(self.new), ('', GREY)
            self.draw()

    def updated(self):
        """The look or the installation has ended."""
        up, self.up = self.up, None
        if up.installing and not up.error:
            core.restart('--updated')          # (the window runs the old files until it is opened again)
            return self.root.destroy()
        if up.error:
            self.up_said = (up.error, RED)
        else:
            self.new, self.up_said, self.looked = up.release, ('', GREY), True
            self.news.configure(state='normal')
            self.news.delete('1.0', 'end')
            self.news.insert('end', up.release.what_changed() if up.release else '', 'item')
            self.news.tag_configure('item', lmargin2=self.font(10).measure('•  '))
            self.news.configure(state='disabled')
        self.draw()

    def finish(self, g):
        """Builds what an update changed, from the game files of the last build"""
        c = core.finish_choice(g)
        if c and not self.run:
            self.g, self.kind, self.shortcut, self.failed = g, 'folder', False, ''
            self.var['folder'].set(c.folder)
            self.page = 'files'
            self.build()

    def choose_game(self, g):
        if g is not self.g:                    # the files chosen for another game are not this one's (the keys are)
            self.g, self.kind, self.failed = g, 'file', ''
            for n in ('game', 'update', 'folder'):
                self.var[n].set('')
        self.go('play' if core.is_built(g=g) else 'files')

    def msvc(self):
        try:
            subprocess.Popen(['cmd', '/k'] + WINGET, creationflags=getattr(subprocess, 'CREATE_NEW_CONSOLE', 0))
        except OSError:
            pass

    def tick(self):
        """Ten times a second: what the install printed; once a second, how far it is."""
        if self.run:
            dirty = False
            new = []
            for kind, v in self.run.poll():
                if kind == 'line':
                    stage = self.prog.stage, round(self.prog.fraction(), 3)
                    self.prog.line(v)
                    dirty |= stage != (self.prog.stage, round(self.prog.fraction(), 3))
                    if not v.startswith('##ssbu ') and not v[:1].isdigit():
                        new.append(v)
                else:
                    stopped, self.run = self.run.stopped, None
                    dirty = True
                    self.asking = None
                    if v == 0 and not stopped:
                        self.prog.finish()
                        self.page, self.error = 'play', None
                    else:
                        self.failed = 'You stopped it. Everything finished so far is kept.' if stopped else self.prog.reason(v)
                        self.details = self.details or not stopped
            if new:
                self.log.configure(state='normal')
                self.log.insert('end', '\n'.join(new) + '\n')
                self.log.see('end')
                self.log.configure(state='disabled')
            if self.run and self.prog.step == 'compile' and time.time() - getattr(self, 'seen', 0) > 1:
                self.seen = time.time()
                count = core.compiled(core.build_dir(g=self.g))
                if count[1] and count != self.count:
                    self.count = count
                    self.prog.part(count[0] / count[1])
                    dirty = True
            if dirty:
                self.draw()
        if self.up:
            if self.up.done:
                self.updated()
                if not self.root.children:     # the window was closed for the new one
                    return
            elif self.up.said != self.up_said[0] and self.page == 'updates':
                self.up_said = (self.up.said, GREY)
                self.draw()
        self.root.after(100, self.tick)

    # -------------------------------------------------------------------------------- pages
    def draw(self):
        if not self.pending:                   # many changes at once: one drawing
            self.pending = True
            self.root.after_idle(self.draw_now)

    def draw_now(self):
        self.pending = False
        if not self.size:
            return
        self.cv.delete('all')
        self.hits, self.order = {}, []
        self.W, self.H = self.size[0] / self.k, self.size[1] / self.k
        self.w = min(self.W - 88, 900)
        self.x = (self.W - self.w) / 2
        self.header()
        {'game': self.page_game, 'files': self.page_files, 'build': self.page_build, 'play': self.page_play, 'mods': self.page_mods,
         'updates': self.page_updates}[self.page]()

    def header(self):
        s = 30
        self.cv.create_image(self.px(self.x), self.px(20), anchor='nw', image=self.pic('icon', self.px(s), self.app_icon))
        self.text(self.x + s + 11, 20 + s / 2, NAME, 11, WHITE, True, 'w')
        names = [('game', 'Game'), ('files', 'Game files'), ('build', 'Build'), ('play', 'Play'), ('mods', 'Mods'), ('updates', 'Updates')]
        widths = [self.wide(l, 10, True) + 32 for _, l in names]
        total = sum(widths) + (len(names) - 1) * 22 + 10
        x = min(max((self.W - total) / 2, self.x + 190), self.W - total - 12)
        self.box(x, 15, total, 40, CARD, LINE, 20)
        x += 5
        for i, ((page, label), w) in enumerate(zip(names, widths)):
            here = page == self.page
            can = not here and not self.run and not (self.up and self.up.installing) and (page in ('game', 'files', 'updates') or (page == 'play' and core.is_built(g=self.g)) or
                                                     (page == 'mods' and core.is_built()))
            over = focus = False
            if can:
                over, focus = self.hit('step:' + page, x, 20, w, 30, lambda p=page: self.go(p))
            if here or over or focus:
                self.box(x, 20, w, 30, PINK if here else HOVER, None, 15, CARD)
            self.text(x + w / 2, 35, label, 10, ON_PINK if here else TEXT if can else DIM, here, 'center')
            if page == 'updates' and self.new and not here:
                self.box(x + w - 13, 24, 7, 7, PINK, None, 3.5, HOVER if over or focus else CARD)
            x += w
            if i < 3:
                self.mark(x + 2, 26, 18, CHEVRON, DIM, CARD, 0.09)
                x += 22
            elif i < len(names) - 1:           # (not a step: a page of its own)
                self.cv.create_line(self.px(x + 11), self.px(27), self.px(x + 11), self.px(43), fill='#45454d')
                x += 22

    def title(self, title, sub, color=GREY):
        self.text(self.x, 82, title, 19, WHITE, True)
        t = self.text(self.x, 118, sub, 10.5, color, width=self.w)
        return max(160, self.cv.bbox(t)[3] / self.k + 16)

    def label(self, x, y, s):
        self.text(x, y, s, 9, GREY, True)

    def field(self, n, y, label, hint, title, types):
        bad = self.error and self.error[0] == n
        lw, bw, h = 76, 116, 36
        x, w = self.x + lw, self.w - lw - bw - 12
        self.text(self.x, y + h / 2, label, 10, RED if bad else GREY, anchor='w')
        over, _ = self.hit('field:' + n, x, y, w, h, self.entries[n].focus_set)
        mine = self.root.focus_get() is self.entries[n]
        self.box(x, y, w, h, FIELD, RED if bad else PINK if mine else LINE)
        e = self.entries[n]
        if self.var[n].get() or mine:
            self.cv.create_window(self.px(x + 12), self.px(y + 6), anchor='nw', window=e, width=self.px(w - 24), height=self.px(h - 12))
        else:
            self.text(x + 12, y + h / 2, hint, 10, DIM, anchor='w')
        self.button('browse:' + n, x + w + 12, y, bw, h, 'Browse…', lambda: self.browse(n, title, types))

    def tickbox(self, name, x, y, w, on, label, sub, do):
        over, focus = self.hit(name, x, y - 4, w, 50, do)
        self.box(x, y, 20, 20, (PINK_HI if over else PINK) if on else (HOVER if over else FIELD),
                 WHITE if focus and on else PINK if focus else None if on else '#4a4a52', 5)
        if on:
            self.mark(x + 1, y + 1, 18, CHECK, ON_PINK, PINK_HI if over else PINK, 0.13)
        self.text(x + 32, y + 1, label, 10.5, TEXT)
        self.text(x + 32, y + 23, sub, 9, GREY, width=w - 32)

    def page_game(self):
        y = self.title('Choose a game', 'You need your own copy of it. Each game is built by itself, and you can build more than one.')
        h = 78
        for g in games.GAMES:
            over, focus = self.hit('game:' + g.id, self.x, y, self.w, h, lambda g=g: self.choose_game(g))
            bg = FIELD if over else CARD
            self.box(self.x, y, self.w, h, bg, PINK if focus or over else LINE, 10)
            self.text(self.x + 24, y + 28, g.name, 12.5, WHITE, True, 'w')
            self.text(self.x + 24, y + 53, g.note, 10, GREY, anchor='w')
            built = core.is_built(g=g)
            tag = 'Built' if built else 'Playable' if g.playable else 'Early'
            w = self.wide(tag, 9.5, True) + 26
            x = self.x + self.w - 56 - w
            self.box(x, y + h / 2 - 13, w, 26, PINK if built else HOVER, None, 13, bg)
            self.text(x + w / 2, y + h / 2, tag, 9.5, ON_PINK if built else WHITE if g.playable else GREY, True, 'center')
            self.mark(self.x + self.w - 42, y + h / 2 - 10, 20, CHEVRON, WHITE if over or focus else DIM, bg, 0.09)
            y += h + 12

    def page_files(self):
        self.title('Build your game', 'Choose your own copy of %s. The rest happens by itself, once.' % self.g.name)
        y = 160
        self.label(self.x, y, 'GAME FILES')
        y += 22
        self.box(self.x, y, self.w, 96, CARD, LINE, 10)
        for i, (kind, label, sub) in enumerate((('file', 'Game file', '.xci, .nsp or .nsz'), ('folder', 'Unpacked folder', 'exefs and romfs inside'))):
            ry = y + 48 * i
            over, focus = self.hit('kind:' + kind, self.x + 1, ry + 1, self.w - 2, 46, lambda k=kind: self.set(kind=k, error=None))
            on = self.kind == kind
            self.box(self.x + 20, ry + 14, 20, 20, PINK if on else HOVER if over else CARD, WHITE if focus else None if on else '#5a5a63', 10, CARD)
            if on:
                self.box(self.x + 26, ry + 20, 8, 8, ON_PINK, None, 4, PINK)
            self.text(self.x + 54, ry + 24, label, 10.5, WHITE if on or over else TEXT, anchor='w')
            self.text(self.x + 54 + self.wide(label, 10.5) + 12, ry + 24, sub, 10, DIM, anchor='w')
            if i:
                self.cv.create_line(self.px(self.x + 20), self.px(ry), self.px(self.x + self.w - 20), self.px(ry), fill=LINE)
        y += 112
        pk = ('Switch game files', '*.xci *.nsp *.nsz')
        if self.kind == 'file':
            self.field('game', y, 'Game', 'The game itself', 'Choose your game file', pk)
            self.field('update', y + 46, 'Update', '%sthe %s update' % ('Optional: ' if '1.0.0' in self.g.builds.values() else 'Needed: ', self.g.update), 'Choose the update file', pk)
            self.field('keys', y + 92, 'Keys', 'prod.keys from your own Switch', 'Choose your prod.keys', ('Switch keys', '*.keys'))
        else:
            self.field('folder', y, 'Folder', 'The folder with exefs and romfs inside', 'Choose the unpacked folder', None)
            self.text(self.x + 76, y + 48, 'No keys are needed for an unpacked folder.', 9.5, GREY)
        y += 152
        self.label(self.x, y, 'OPTIONS')
        half = (self.w - 24) / 2
        if self.g.playable:
            self.tickbox('shortcut', self.x, y + 26, half, self.shortcut, 'Add to my apps and desktop' if core.LINUX else 'Add shortcuts',
                         'Start the game like any other program.', lambda: self.set(shortcut=not self.shortcut))
        self.tickbox('light', self.x + (half + 24 if self.g.playable else 0), y + 26, half, self.light, 'Keep my PC fast while it builds',
                     'Uses half of your processor, so it takes longer.', lambda: self.set(light=not self.light))
        b = self.H - 64
        if self.error:
            self.text(self.x, b - 34, self.error[1], 10, RED, width=self.w)
        free, need = core.free_gb(), self.g.need_gb
        built = core.is_built(g=self.g)
        low = free < need and not built
        self.bar(self.x, b + 16, 130, 6, need / max(free, need))
        self.text(self.x + 144, b + 19, 'Needs %d GB · %d GB free' % (need, free), 9.5, RED if low else GREY, anchor='w')
        bw = 156
        self.button('build', self.x + self.w - bw, b, bw, 38, 'Build the game', self.build, True, 10.5)
        self.text(self.x + self.w - bw - 16, b + 19, '15 min to 2 hours, once', 9.5, DIM, anchor='e')

    def page_build(self):
        p, bad = self.prog, self.failed
        stopped = bad.startswith('You stopped')
        if bad:
            y = self.title('Build stopped', bad if len(bad) < 400 else bad[:400] + ' …', GREY if stopped else RED)
        else:
            y = self.title('Building your game', 'You can keep using your PC. This only happens once.')
        rows = core.STAGES
        rh = 44
        self.box(self.x, y, self.w, rh * len(rows) + 12, CARD, LINE, 10)
        for i, name in enumerate(rows):
            ry = y + 6 + rh * i
            state = 'done' if i < p.stage else 'bad' if bad and i == p.stage else 'now' if i == p.stage else 'next'
            cx, cy = self.x + 20, ry + 12
            if state == 'done':
                self.box(cx, cy, 20, 20, PINK, None, 10, CARD)
                self.mark(cx + 3, cy + 3, 14, CHECK, ON_PINK, PINK, 0.15)
            elif state == 'bad':
                self.box(cx, cy, 20, 20, GREY if stopped else RED, None, 10, CARD)
                self.mark(cx + 3, cy + 3, 14, CROSS, CARD, GREY if stopped else RED, 0.15)
            elif state == 'now':
                self.box(cx, cy, 20, 20, CARD, PINK, 10, CARD)
                self.box(cx + 6, cy + 6, 8, 8, PINK, None, 4, CARD)
            else:
                self.box(cx, cy, 20, 20, CARD, '#45454d', 10, CARD)
            self.text(self.x + 54, ry + rh / 2, name, 10.5, WHITE if state == 'now' else TEXT if state in ('done', 'bad') else DIM, state == 'now', 'w')
            note = ''
            if state == 'done':
                note = 'Done'
            elif state == 'now' and p.step == 'compile' and self.count[1]:
                note = '%d of %d parts' % self.count
            elif state == 'now' and p.step == 'dump' and p.done_part:
                note = '%d%%' % (p.done_part * 100)
            self.text(self.x + self.w - 20, ry + rh / 2, note, 10, GREY, anchor='e')
        y += rh * len(rows) + 34
        self.bar(self.x, y, self.w, 8, max(0.01, p.fraction()))
        y += 20
        self.text(self.x, y, '%d%%' % (p.fraction() * 100), 10.5, WHITE, True)
        if p.step == 'compile' and not bad:    # no time left: the first parts take about ten times as long as the last
            self.text(self.x + 54, y, 'The first parts take the longest.', 10.5, GREY)
        self.link('details', self.x + self.w, y, 'Hide details' if self.details else 'Show details', lambda: self.set(details=not self.details), 'ne')
        b = self.H - 64
        y += 34
        if self.details and b - 24 - y > 40:
            self.box(self.x, y, self.w, b - 24 - y, CARD, LINE, 10)
            self.cv.create_window(self.px(self.x + 14), self.px(y + 10), anchor='nw', window=self.log, width=self.px(self.w - 28), height=self.px(b - 44 - y))
            self.log.see('end')
        right = self.x + self.w
        if self.asking:
            self.text(self.x, b + 19, 'Stop building? Everything finished so far is kept.', 10.5, TEXT, anchor='w')
            self.button('stop-yes', right - 110, b, 110, 38, 'Stop', self.stop)
            self.button('stop-no', right - 110 - 12 - 140, b, 140, 38, 'Keep building', lambda: self.ask(None), True)
        elif bad:
            self.button('again', right - 130, b, 130, 38, 'Continue' if stopped else 'Try again', self.build, True)
            self.button('back', right - 130 - 12 - 130, b, 130, 38, 'Change files', lambda: self.set(page='files', failed='', error=None))
            if p.action == 'msvc' and not core.LINUX:
                self.button('msvc', self.x, b, 250, 38, 'Get Microsoft\'s build tools', self.msvc)
        else:
            self.button('stop', right - 110, b, 110, 38, 'Stop', lambda: self.ask('stop'))

    def page_play(self):
        cx = self.W / 2
        y = max(130, self.H / 2 - 210)
        self.box(cx - 36, y, 72, 72, PINK, None, 36)
        self.mark(cx - 25, y + 11, 50, CHECK, ON_PINK, PINK, 0.1)
        self.text(cx, y + 108, 'Ready to play' if self.g.playable else 'It is built', 21, WHITE, True, 'center')
        self.text(cx, y + 140, 'Press Play to start %s.' % self.g.short if self.g.playable else '%s: %s' % (self.g.short, self.g.note), 10.5, GREY, anchor='center')
        self.button('play', cx - 100, y + 172, 200, 46, 'Play' if self.g.playable else 'Try it', self.play, True, 12)
        if self.error and self.error[0] == 'play':
            self.text(cx, y + 236, self.error[1], 10, GREY, anchor='center')
        elif self.g in core.to_finish():
            label = 'The update changed this game\'s build. Finish building'
            self.link('finish', cx - self.wide(label, 10) / 2, y + 228, label, lambda: self.finish(self.g))
        tips = (('F1', 'Settings: resolution, upscaling and mouse controls'), ('Tab', 'Hold to fast-forward'))
        w = 470
        y += 262
        self.box(cx - w / 2, y, w, 92, CARD, LINE, 10)
        for i, (key, what) in enumerate(tips):
            ry = y + 10 + 36 * i
            self.box(cx - w / 2 + 20, ry + 5, 44, 26, HOVER, '#45454d', 6, CARD)
            self.text(cx - w / 2 + 42, ry + 18, key, 9.5, WHITE, True, 'center')
            self.text(cx - w / 2 + 80, ry + 18, what, 10, GREY, anchor='w')

    def page_updates(self):
        mine, up, new, right, b = update.current(), self.up, self.new, self.x + self.w, self.H - 64
        y = self.title('Updates', 'New versions come from this project\'s page on GitHub. Your games, saves, mods and settings stay as they are.')
        self.box(self.x, y, self.w, 64, CARD, LINE, 10)
        self.text(self.x + 24, y + 32, 'You have version %s' % update.spoken(mine), 11, WHITE, True, 'w')
        busy = up is not None
        said = ('Installing …' if up.installing else 'Looking for a new version …') if busy else 'Version %s is out' % new.name if new else 'This is the newest version' if self.looked and self.up_said[1] != RED else ''
        self.text(right - 24, y + 32, said, 10.5, PINK if new and not busy else GREY, anchor='e')
        y += 84
        todo = [] if busy else core.to_finish()
        for g in todo:
            self.box(self.x, y, self.w, 56, CARD, LINE, 10)
            self.text(self.x + 24, y + 28, self.cut('%s: the update changed how it is built.' % g.short, 10.5, self.w - 210), 10.5, TEXT, anchor='w')
            self.button('finish:' + g.id, right - 160, y + 12, 140, 32, 'Finish building', lambda g=g: self.finish(g), not new, 9.5, CARD)
            y += 66
        if new:
            self.label(self.x, y, 'WHAT CHANGED')
            y += 22
            h = b - 52 - y
            if h > 40:
                self.box(self.x, y, self.w, h, CARD, LINE, 10)
                self.cv.create_window(self.px(self.x + 20), self.px(y + 14), anchor='nw', window=self.news, width=self.px(self.w - 40), height=self.px(h - 28))
        text, color = self.up_said
        if text:
            self.text(self.x, b - 38, text, 10, color, width=self.w)
        if busy:
            return
        if new:
            self.button('update', right - 170, b, 170, 38, 'Update', self.update, True)
        self.button('look', right - 150 - (182 if new else 0), b, 150, 38, 'Look again', self.look)

    def small(self, name, x, y, lines, do, color=GREY, on=True):
        """A square button with a drawn sign"""
        if on:
            over, focus = self.hit(name, x, y, 30, 30, do)
            self.box(x, y, 30, 30, HOVER if over else CARD, PINK if focus else None, 6, CARD)
            self.mark(x + 7, y + 7, 16, lines, WHITE if over or focus else color, HOVER if over else CARD, 0.11)
        else:
            self.mark(x + 7, y + 7, 16, lines, '#3a3a41', CARD, 0.11)

    def rows(self, y, bottom, n, h, draw):
        """A list that scrolls: the rows that fit, and how many are out of sight"""
        fit = max(1, int((bottom - y) // h))
        self.scroll = min(self.scroll, max(0, n - fit))
        shown = min(n, fit)
        self.box(self.x, y, self.w, h * shown, CARD, LINE, 10)
        for i in range(shown):
            if i:
                self.cv.create_line(self.px(self.x + 20), self.px(y + h * i), self.px(self.x + self.w - 20), self.px(y + h * i), fill=LINE)
            draw(self.scroll + i, y + h * i)
        if n > fit:
            part, tall = fit / n, h * shown - 20
            self.box(self.x + self.w - 7, y + 10 + tall * self.scroll / n, 4, max(12, tall * part), '#45454d', None, 2, CARD)

    def cut(self, s, size, w, bold=False):
        """Text shortened to a width"""
        if self.wide(s, size, bold) <= w:
            return s
        while s and self.wide(s + '…', size, bold) > w:
            s = s[:-1]
        return s.rstrip() + '…'

    def page_mods(self):
        if self.open_mod:
            mod = next((m for m in self.mods or [] if m['name'] == self.open_mod), None)
            if mod:
                return self.page_items(mod)
            self.open_mod = None
        y = self.title('Mods', 'Mods change the next time you start the game. When two mods change the same thing, the upper one wins.')
        b, right = self.H - 64, self.x + self.w
        if not self.mods:
            text = 'Looking at your mods …' if self.mods is None else 'No mods yet. Add a .zip, a .7z or a folder, or a Mii or creation somebody shared (.ltd).'
            self.box(self.x, y, self.w, 110, CARD, LINE, 10)
            self.text(self.W / 2, y + 55, text, 10.5, GREY, anchor='center')
        else:
            self.rows(y, b - 52, len(self.mods), 58, self.mod_row)
        said, color = self.mod_said
        if self.asking and self.asking[0] == 'remove':
            self.text(self.x, b + 19, self.cut('Remove %s? It is deleted from the mods folder.' % self.asking[1], 10.5, self.w - 260), 10.5, TEXT, anchor='w')
            self.button('mod-yes', right - 110, b, 110, 38, 'Remove', lambda n=self.asking[1]: self.mod_do('remove', n))
            self.button('mod-no', right - 110 - 12 - 110, b, 110, 38, 'Keep', lambda: self.ask(None), True)
            return
        if said:
            self.text(self.x, b - 38, said, 10, color, width=self.w)
        self.button('mod-folder', right - 150 - 12 - 150, b, 150, 38, 'Add a folder…', lambda: self.mod_add(True))
        self.button('mod-file', right - 150, b, 150, 38, 'Add a mod…', lambda: self.mod_add(False), True)

    def mod_row(self, i, y):
        m, n, right = self.mods[i], self.mods[i]['name'], self.x + self.w
        busy = self.mod_call is not None
        if m['island']:
            self.mark(self.x + 29, y + 20, 18, GIFT, PINK, CARD, 0.1)
        else:
            over, focus = self.hit('mod-on:%d' % i, self.x + 16, y + 14, 46, 30, lambda: self.mod_do('off' if m['on'] else 'on', n))
            self.box(self.x + 20, y + 19, 36, 20, (PINK_HI if over else PINK) if m['on'] else ('#45454d' if over else '#35353b'), WHITE if focus else None, 10, CARD)
            self.box(self.x + (39 if m['on'] else 23), y + 22, 14, 14, ON_PINK if m['on'] else GREY, None, 7, (PINK_HI if over else PINK) if m['on'] else ('#45454d' if over else '#35353b'))
        end = right - 130 - (142 if m['island'] else 0)
        room = end - self.x - 76
        self.text(self.x + 74, y + 20, self.cut(n, 10.5, room, True), 10.5, WHITE if m['on'] or m['island'] else GREY, True, 'w')
        warn = m['warnings'][0] if m['warnings'] else ''
        self.text(self.x + 74, y + 39, self.cut(warn or m['what'][:1].upper() + m['what'][1:], 9, room), 9, '#ffcf8f' if warn else GREY, anchor='w')
        if m['island']:
            self.button('mod-open:%d' % i, right - 262, y + 13, 130, 32, 'Add to island', lambda: self.set(open_mod=n, scroll=0, mod_said=('', GREY)), size=9.5, bg=CARD)
        else:
            self.small('mod-up:%d' % i, right - 116, y + 14, UP, lambda: self.mod_do('up', n), on=i > 0 and not busy)
            self.small('mod-down:%d' % i, right - 82, y + 14, DOWN, lambda: self.mod_do('down', n), on=i < len(self.mods) - 1 and not busy)
        self.small('mod-remove:%d' % i, right - 48, y + 14, CROSS, lambda: self.ask(('remove', n)))

    def page_items(self, m):
        b, right = self.H - 64, self.x + self.w
        items = m['items']
        picking = self.asking if self.asking and self.asking[0] == 'resident' else None
        if picking:
            y = self.title('Who moves out?', '%s takes the place of a resident, and gets their home, friends and level.' % picking[2])
            self.rows(y, b - 52, len(self.residents), 46, lambda i, y: (
                self.text(self.x + 24, y + 23, self.residents[i], 10.5, WHITE, anchor='w'),
                self.button('who:%d' % i, right - 140, y + 7, 116, 32, 'Replace', lambda n=self.residents[i]: self.mod_do('island', m['name'], picking[1], '--as', n), size=9.5, bg=CARD)))
            return self.button('item-back', right - 110, b, 110, 38, 'Back', lambda: self.ask(None))
        y = self.title(m['name'], 'These go into your saved island, so close the game first. They stay there even if you remove the mod.')
        if not self.residents:
            self.mod_said = ('You need an island first: start the game, make your first Mii, let it save, then come back.', '#ffcf8f')

        def row(i, y):
            it = items[i]
            self.text(self.x + 24, y + 23, self.cut(it['name'], 10.5, self.w - 260), 10.5, WHITE, anchor='w')
            if self.residents and not self.mod_call:
                if it['mii']:
                    self.button('item:%d' % i, right - 140, y + 7, 116, 32, 'Choose who…', lambda: self.set(asking=('resident', it['file'], it['name']), scroll=0), size=9.5, bg=CARD)
                else:
                    self.button('item:%d' % i, right - 140, y + 7, 116, 32, 'Add', lambda: self.mod_do('island', m['name'], it['file']), size=9.5, bg=CARD)
        self.rows(y, b - 52, len(items), 46, row)
        if self.mod_said[0]:
            self.text(self.x, b - 38, self.mod_said[0], 10, self.mod_said[1], width=self.w)
        self.button('item-back', self.x, b, 110, 38, 'Back', lambda: self.set(open_mod=None, scroll=0, mod_said=('', GREY)))
        n = sum(not i['mii'] for i in items)
        if n > 1 and self.residents:
            self.button('item-all', right - 150, b, 150, 38, 'Add all %d' % n, lambda: self.mod_do('island', m['name'], said='Adding %d items …' % n), True)


def main():
    try:                                        # sharp text on scaled displays (125 %, 150 % ...)
        import ctypes
        ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID(NAME)      # the taskbar shows this icon, not Python's
        ctypes.windll.shcore.SetProcessDpiAwareness(1)
    except Exception:
        pass
    core.folder_shortcut()
    root = tk.Tk(className=NAME)
    app = App(root)
    if '--updated' in sys.argv:
        app.page = 'updates'
    root.mainloop()


if __name__ == '__main__':
    main()
