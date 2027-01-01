"""Mod points: places inside the game's functions where a code mod may run (TomoModApi.hook_at, docs/MODDING.md).

    python mod_points.py <folder of the lifted code> <main.elf>

A hook replaces a whole function; a mod point is a call before one instruction, with every register in the context. The list
below holds addresses only, one row per place: game 1.0.0, game 1.0.4. Run after the lift (setup.py); a second run changes nothing.
To add a place: add its row, then `python scripts/setup.py --from lift` (only the files it lies in are compiled again)."""
import os
import re
import struct
import sys

POINTS = (                                            # 1.0.0, 1.0.4
    (0x71000ae1ec, 0x71000e03f0),                     # an actor's size is stored (x19 the actor's part, x19 + 0x468)
    (0x71019e8b7c, 0x710198f7ac),                     # the camera on a Mii: the height it looks at, s0 added to s9
    (0x71019e8b94, 0x710198f7c4),                     # the same, w0 the Mii's height (0 to 127), s11 the part per step of it
    (0x7101f973e4, 0x7101f3b794),                     # a camera's distance grows by s3 for a Mii, w0 its height
)
VERSIONS = {0x25ce6a0: 0, 0x256d250: 1}               # the size of the game's code: the column
HEAD = 'void sky_site_inline(Ctx *c, uint64_t addr);      /* mod_points.py */\n'


def column(elf):
    with open(elf, 'rb') as f:
        h = f.read(64)
        f.seek(struct.unpack_from('<Q', h, 0x20)[0])
        return VERSIONS.get(struct.unpack_from('<Q', f.read(56), 32)[0])


def insert(folder, col):
    """Returns (places set now, places there already)."""
    want = {p[col] for p in POINTS}
    new, old = set(), set()
    line = re.compile(r'^(L_(%s): )(sky_site_inline\()?' % '|'.join('%x' % a for a in want), re.M)
    for n in sorted(os.listdir(folder)):
        if not re.fullmatch(r'c_[0-9a-f]+\.c', n):
            continue
        path = os.path.join(folder, n)
        with open(path, encoding='utf-8') as f:
            s = f.read()
        hit = [(int(m[2], 16), bool(m[3])) for m in line.finditer(s)]
        old |= {a for a, there in hit if there}
        if all(there for _, there in hit):
            continue
        new |= {a for a, there in hit if not there}
        s = line.sub(lambda m: m[0] if m[3] else '%ssky_site_inline(c, 0x%sULL); ' % (m[1], m[2]), s)
        if HEAD not in s:
            at = s.index('#include "funcs.h"\n') + len('#include "funcs.h"\n')
            s = s[:at] + HEAD + s[at:]
        with open(path, 'w', encoding='utf-8') as f:
            f.write(s)
    if want - new - old:
        raise SystemExit('mod_points.py: not found in the lifted code: ' + ', '.join('%x' % a for a in sorted(want - new - old)))
    return len(new), len(old)


if __name__ == '__main__':
    c = column(sys.argv[2])
    print('mod points: %s' % ('%d set, %d there already' % insert(sys.argv[1], c) if c is not None else 'none for this version of the game'))
