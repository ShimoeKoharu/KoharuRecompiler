"""Make the dump folder that scripts/setup.py --dump expects, from your own title packages (PR #38, Acid236).

    python dump_folder.py <base.nsp|base.xci> [<update.nsp|update.xci>] <dump folder> [--exefs-only] [--firmware <folder>] [--game <id>]

Writes <dump>/exefs/ (the ExeFS of the update's Program NCA, or the base game's without an update: main, sdk, rtld,
main.npdm) and <dump>/romfs/ (the base RomFS with the update applied, romfs_extract.py). With --firmware, the system fonts of a firmware dump go to
<dump>/sysdata/fonts (fw_fonts.py). The base game may be a cartridge image (.xci) or an .nsp; so may the update. Keys
come from ~/.switch/prod.keys (and pycryptodome is needed), as for the other tools here. Nothing is written anywhere else.
The packages are checked first (package_check.py), and <dump> gets its name only when it is complete; it must not exist yet
(--exefs-only writes into the folder as it is).
"""
import contextlib
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import package_check as check  # noqa: E402
import games  # noqa: E402  (package_check put scripts/ on the path)
import romfs_extract as rx  # noqa: E402


def extract_exefs(nca, out_dir):
    """The PartitionFs section (fs type 1) of a Program NCA is the ExeFS; its PFS0 starts at the hash table's data
    offset (fs header +0x40), as nca_exefs.py reads it."""
    sec = nca.section(1)
    pfs = struct.unpack('<Q', sec['fs'][0x40:0x48])[0]
    head = nca.read(sec, pfs, 16)
    assert head[:4] == b'PFS0', 'no ExeFS in %s' % nca.name
    count, strings_size = struct.unpack('<II', head[4:12])
    table = nca.read(sec, pfs + 16, 24 * count + strings_size)
    strings = table[24 * count:]
    data = pfs + 16 + 24 * count + strings_size
    os.makedirs(out_dir, exist_ok=True)
    for i in range(count):
        off, size, name_off, _ = struct.unpack('<QQII', table[i * 24:i * 24 + 24])
        name = strings[name_off:strings.index(b'\0', name_off)].decode()
        with open(os.path.join(out_dir, name), 'wb') as f:
            f.write(nca.read(sec, data + off, size))
        print('  exefs %10d  %s' % (size, name))


def main():
    game = games.get(sys.argv[sys.argv.index('--game') + 1]) if '--game' in sys.argv else games.get()
    args = [a for i, a in enumerate(sys.argv[1:]) if not a.startswith('--') and sys.argv[i] != '--game']
    if '--firmware' in sys.argv:
        fw = sys.argv[sys.argv.index('--firmware') + 1]
        args = [a for a in args if a != fw]
    if len(args) < 2:
        print(__doc__)
        return 1
    base_path, update_path, out = (args[0], args[1], args[2]) if len(args) >= 3 else (args[0], None, args[1])
    if update_path and os.path.exists(update_path) and os.path.samefile(base_path, update_path):
        update_path = None                            # the base game given twice (docs/DEVELOPMENT.md): the base game alone
    firmware = sys.argv[sys.argv.index('--firmware') + 1] if '--firmware' in sys.argv else None
    base = rx.Nca(rx.open_package(base_path))
    update = rx.Nca(rx.open_package(update_path)) if update_path else None
    for path, nca in ((base_path, base), (update_path, update)):
        if nca and check.nca_kind(nca, game) == 'other':
            other = games.of_title(check.nca_title(nca))
            raise SystemExit('%s is %s, not %s%s' % (path, other.name if other else 'another title', game.name,
                                                     ': go back and choose that game' if other else ''))

    def patch(n):
        return check.nca_kind(n, game) == 'update'
    if update and patch(base) and not patch(update):  # given the other way round
        print('base and update were given the other way round: swapped')
        base, update = update, base
    if not update and patch(base):
        raise SystemExit('%s is an update, not the game itself: give the base game too (base first, then the update)' % base_path)
    if update and patch(base):
        raise SystemExit('both files are updates: give the game itself and one update')
    if update and not patch(update):
        raise SystemExit('neither file is an update: give the game itself, and the update %s if you have it' % game.update)
    for label, nca in (('base', base), ('update', update)):
        if nca:
            print('%-6s %s  program NCA %s, title %016x' % (label, type(nca.nsp).__name__.upper(), nca.name,
                                                           struct.unpack('<Q', nca.header[0x210:0x218])[0]))
    exefs_only = '--exefs-only' in sys.argv
    if not exefs_only and os.path.lexists(out):
        raise SystemExit('%s already exists: choose another folder, or remove it first' % out)
    for nca in (base, update):
        if nca:
            print('checking %s for damage ...' % nca.name, flush=True)
            check.verify_nca(nca.nsp, nca.name)
    with contextlib.nullcontext(out) if exefs_only else check.finished_dir(out) as tmp:
        extract_exefs(update or base, os.path.join(tmp, 'exefs'))
        if not exefs_only:
            rx.extract(base, update, os.path.join(tmp, 'romfs'))
        if firmware:
            r = subprocess.run([sys.executable, os.path.join(HERE, 'fw_fonts.py'), firmware, os.path.join(tmp, 'sysdata', 'fonts')])
            if r.returncode:                  # the fonts are optional (open-source fonts are used without them): never stop the dump
                print('note: the system fonts could not be read from %s (code %d): the open-source fonts are used' % (firmware, r.returncode))
    print('dump folder ready: python scripts/setup.py --dump "%s"' % os.path.abspath(out))
    return 0


if __name__ == '__main__':
    sys.exit(main())
