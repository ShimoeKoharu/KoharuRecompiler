"""Checks made before a dump folder is written (dump_folder.py): the right title, an undamaged file, enough space, and a
folder that only gets its final name once everything is in it.
"""
import contextlib
import hashlib
import os
import re
import shutil
import struct

BASE_ID = 0x010051F0207B2000                 # Tomodachi Life: Living the Dream
UPDATE_ID = 0x010051F0207B2800               # its update
CHUNK = 8 << 20


def title_kind(title_id):
    return {BASE_ID: 'base', UPDATE_ID: 'update'}.get(title_id, 'other')


def nca_kind(nca):
    """'base', 'update' or 'other' for a Program NCA (romfs_extract.Nca). An update's Program NCA carries the game's own
    program id: its rights id (when it has one) or its patch RomFS tells it apart."""
    rights = nca.header[0x230:0x240]
    title = struct.unpack('>Q', rights[:8])[0] if any(rights) else struct.unpack('<Q', nca.header[0x210:0x218])[0]
    kind = title_kind(title)
    if kind == 'base' and any(s['type'] == 0 and s['crypto'] == 4 for s in nca.sections):
        return 'update'
    return kind


def verify_nca(package, name):
    """An NCA is named after the first 16 bytes of its SHA-256: a file that does not match its name is damaged. A loose .nca
    somebody renamed cannot be checked, and is taken as it is."""
    stem = os.path.basename(name).split('.')[0].lower()
    if not re.fullmatch(r'[0-9a-f]{32}', stem):
        print('note: %s is not named after its contents: it is not checked for damage' % name)
        return
    size = package.files[name][1]
    digest, pos = hashlib.sha256(), 0
    while pos < size:
        data = package.read(name, pos, min(CHUNK, size - pos))
        if not data:                          # the package ends before the file does
            break
        digest.update(data)
        pos += len(data)
    if digest.hexdigest()[:32] != stem:
        raise SystemExit('%s inside the game file is damaged (%s): its contents do not match its checksum. Dump the game again, '
                         'or copy the file again.' % (name, 'it is cut short' if pos < size else 'changed data'))


def need_space(folder, size):
    """`folder`: an existing folder on the drive that will hold `size` more bytes."""
    free = shutil.disk_usage(folder).free
    if free < size:
        raise SystemExit('not enough free space in %s: %.1f GB needed, %.1f GB free' % (folder, size / 2 ** 30, free / 2 ** 30))


@contextlib.contextmanager
def finished_dir(final):
    """Yields <final>.partial to write into; it becomes <final> when the block ends without an error, and is removed
    otherwise. So a folder called <final> is always complete."""
    final = os.path.abspath(final)
    partial = final + '.partial'
    if os.path.lexists(final):
        raise SystemExit('%s already exists: choose another folder, or remove it first' % final)
    if os.path.isdir(partial):                # an earlier run was killed
        shutil.rmtree(partial)
    os.makedirs(partial)
    try:
        yield partial
        os.rename(partial, final)
    except BaseException:
        shutil.rmtree(partial, ignore_errors=True)
        raise
