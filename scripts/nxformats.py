"""The game's own file formats, as far as mods need them: BYML (parameter tables), RESTBL (the table of file sizes) and zstd.

Written for this project from the formats' public descriptions and the game's files; standard library and zstandard only."""
import struct
import zlib


def unzs(data):
    import zstandard
    return zstandard.ZstdDecompressor().decompress(data, max_output_size=1 << 30)


def zs(data, level=12):
    import zstandard
    return zstandard.ZstdCompressor(level=level, write_content_size=True).compress(data)


# ------------------------------------------------------------------------------------------------------------------ BYML
# Values: str, bool, None, int (s32), float (f32), list, dict; the types Python cannot tell apart are these.
class U32(int):
    pass


class S64(int):
    pass


class U64(int):
    pass


class F64(float):
    pass


class Blob(bytes):                                     # binary data
    pass


class Hashed(dict):                                    # a dictionary whose keys are u32 hashes
    pass


STR, BLOB, LIST, DICT, TEXTS, HASHED = 0xA0, 0xA1, 0xC0, 0xC1, 0xC2, 0x20
BOOL, INT, FLOAT, UINT, LONG, ULONG, DOUBLE, NULL = 0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xFF
KINDS = ((bool, BOOL), (type(None), NULL), (str, STR), (U32, UINT), (S64, LONG), (U64, ULONG), (int, INT), (F64, DOUBLE),
         (float, FLOAT), (Hashed, HASHED), (dict, DICT), (list, LIST), (Blob, BLOB))
WIDE = {LONG: ('<q', S64), ULONG: ('<Q', U64), DOUBLE: ('<d', F64)}


def _u24(d, p):
    return d[p] | d[p + 1] << 8 | d[p + 2] << 16


def byml_read(d):
    """-> (version, root)"""
    magic, version, keys_at, texts_at, root_at = struct.unpack_from('<2sHIII', d)
    if magic != b'YB':
        raise ValueError('not a BYML file')

    def table(at):
        if not at:
            return []
        n = _u24(d, at + 1)
        offs = struct.unpack_from('<%dI' % (n + 1), d, at + 4)
        return [d[at + offs[i]:d.index(b'\0', at + offs[i])].decode('utf-8') for i in range(n)]
    keys, texts = table(keys_at), table(texts_at)

    def value(kind, raw, at):
        if kind == STR:
            return texts[raw]
        if kind == BOOL:
            return bool(raw)
        if kind == INT:
            return struct.unpack_from('<i', d, at)[0]
        if kind == FLOAT:
            return struct.unpack_from('<f', d, at)[0]
        if kind == UINT:
            return U32(raw)
        if kind == NULL:
            return None
        if kind in WIDE:
            return WIDE[kind][1](struct.unpack_from(WIDE[kind][0], d, raw)[0])
        return node(raw)

    def node(at):
        kind, n = d[at], _u24(d, at + 1)
        if kind == LIST:
            first = at + 4 + (n + 3 & ~3)
            return [value(d[at + 4 + i], struct.unpack_from('<I', d, first + 4 * i)[0], first + 4 * i) for i in range(n)]
        if kind == DICT:
            return {keys[_u24(d, p)]: value(d[p + 3], struct.unpack_from('<I', d, p + 4)[0], p + 4) for p in range(at + 4, at + 4 + 8 * n, 8)}
        if kind == HASHED:
            out = Hashed()
            for i in range(n):
                h, raw = struct.unpack_from('<II', d, at + 4 + 8 * i)
                out[h] = value(d[at + 4 + 8 * n + i], raw, at + 8 + 8 * i)
            return out
        if kind == BLOB:
            size = struct.unpack_from('<I', d, at + 4)[0]
            return Blob(d[at + 8:at + 8 + size])
        raise ValueError('BYML: unknown kind 0x%02x at 0x%x' % (kind, at))
    return version, node(root_at) if root_at else None


def _kind(v):
    for cls, kind in KINDS:
        if isinstance(v, cls):
            return kind
    raise TypeError('no BYML kind for %r' % type(v))


def byml_write(version, root):
    keys, texts = set(), set()

    def collect(v):
        if isinstance(v, str):
            texts.add(v)
        elif isinstance(v, dict):
            if not isinstance(v, Hashed):
                keys.update(v)
            for x in v.values():
                collect(x)
        elif isinstance(v, list):
            for x in v:
                collect(x)
    collect(root)
    out, done = bytearray(16), {}

    def table(names):
        names = sorted(names, key=lambda s: s.encode())
        if not names:
            return 0, {}
        at, blob, offs = len(out), b'', []
        for s in names:
            offs.append(4 + 4 * (len(names) + 1) + len(blob))
            blob += s.encode() + b'\0'
        offs.append(4 + 4 * (len(names) + 1) + len(blob))
        out.extend(bytes([TEXTS]) + len(names).to_bytes(3, 'little') + struct.pack('<%dI' % len(offs), *offs) + blob)
        out.extend(bytes(-len(out) % 4))
        return at, {s: i for i, s in enumerate(names)}
    keys_at, key_no = table(keys)
    texts_at, text_no = table(texts)

    def same(v):                                       # equal parts are written once
        kind = _kind(v)
        if kind == LIST:
            return kind, tuple(same(x) for x in v)
        if kind in (DICT, HASHED):
            return kind, tuple((k, same(v[k])) for k in sorted(v))
        return kind, struct.pack('<d', v) if kind in (FLOAT, DOUBLE) else v

    def raw(kind, v):
        if kind == STR:
            return text_no[v]
        if kind in (BOOL, UINT):
            return int(v)
        if kind == INT:
            return v & 0xffffffff
        if kind == FLOAT:
            return struct.unpack('<I', struct.pack('<f', v))[0]
        return 0 if kind == NULL else node(v)

    def node(v):
        key, kind = same(v), _kind(v)
        if key in done:
            return done[key]
        at = done[key] = len(out)
        if kind in WIDE:
            out.extend(struct.pack(WIDE[kind][0], v))
            return at
        if kind == BLOB:
            out.extend(bytes([BLOB, 0, 0, 0]) + struct.pack('<I', len(v)) + v + bytes(-len(v) % 4))
            return at
        items = list(enumerate(v)) if kind == LIST else sorted(v.items(), key=(lambda kv: kv[0].encode()) if kind == DICT else None)
        kinds = [_kind(x) for _, x in items]
        n = len(items)
        out.extend(bytes([kind]) + n.to_bytes(3, 'little'))
        if kind == LIST:
            out.extend(bytes(kinds) + bytes(-n % 4))
            places = [len(out) + 4 * i for i in range(n)]
            out.extend(bytes(4 * n))
        elif kind == DICT:
            places = [len(out) + 8 * i + 4 for i in range(n)]
            for (k, _), t in zip(items, kinds):
                out.extend(key_no[k].to_bytes(3, 'little') + bytes([t]) + bytes(4))
        else:
            places = [len(out) + 8 * i + 4 for i in range(n)]
            for k, _ in items:
                out.extend(struct.pack('<II', k, 0))
            out.extend(bytes(kinds) + bytes(-n % 4))
        for p, (_, x), t in zip(places, items, kinds):
            struct.pack_into('<I', out, p, raw(t, x))
        return at
    root_at = node(root) if root is not None else 0
    struct.pack_into('<2sHIII', out, 0, b'YB', version, keys_at, texts_at, root_at)
    return bytes(out)


# ---------------------------------------------------------------------------------------------------------------- RESTBL
class SizeTable:
    """path of a file (without .zs) -> the memory the game sets aside for it"""
    def __init__(self, d):
        self.version, self.width, n, m = struct.unpack_from('<IIII', d, 6)
        if d[:6] != b'RESTBL':
            raise ValueError('not a size table')
        self.by_crc = dict(struct.iter_unpack('<II', d[22:22 + 8 * n]))
        at, row = 22 + 8 * n, self.width + 4
        self.by_name = {d[p:p + self.width].split(b'\0')[0].decode(): struct.unpack_from('<I', d, p + self.width)[0]
                        for p in range(at, at + row * m, row)}

    @staticmethod
    def name(path):
        return path[:-3] if path.endswith('.zs') else path

    def get(self, path):
        k = self.name(path)
        return self.by_name.get(k, self.by_crc.get(zlib.crc32(k.encode())))

    def set(self, path, size):
        k = self.name(path)
        if k in self.by_name:
            self.by_name[k] = size
        else:
            self.by_crc[zlib.crc32(k.encode())] = size

    def write(self):
        out = [b'RESTBL', struct.pack('<IIII', self.version, self.width, len(self.by_crc), len(self.by_name))]
        out += [struct.pack('<II', k, self.by_crc[k]) for k in sorted(self.by_crc)]
        out += [k.encode().ljust(self.width, b'\0') + struct.pack('<I', v) for k, v in sorted(self.by_name.items())]
        return b''.join(out)
