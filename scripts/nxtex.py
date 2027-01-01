"""Pictures in the game's texture formats, for mods: the block-linear order of the Switch's graphics chip, BC1 / BC3 (the
pictures a player draws), ASTC 6x5 (the Mii editor's icons) and adding a picture to a BNTX container. Needs Pillow."""
import io
import struct

GOB_W, GOB_H = 64, 8                                    # bytes, rows


def block_log2(rows, most=4):
    """The block height (log2, in gobs) the game gives a picture of so many rows of texture blocks"""
    n = most
    while n and rows <= GOB_H << (n - 1):
        n -= 1
    return n


def swizzled_size(width, rows, log2):
    tall = GOB_H << log2
    return (width + 63 & ~63) * ((rows + tall - 1) // tall * tall)


def _places(width, rows, unit, log2):
    """(offset in rows of `width` bytes, offset in the swizzled picture) of every run of `unit` bytes (at most 16)"""
    gobs, tall = (width + 63) // 64, GOB_H << log2
    for y in range(rows):
        base = y // tall * gobs * (512 << log2) + (y % tall) // 8 * 512
        row = (y & 6) << 5 | (y & 1) << 4
        for x in range(0, width, unit):
            b = x & 63
            yield y * width + x, base + x // 64 * (512 << log2) + row + ((b & 32) << 3 | (b & 16) << 1 | b & 15)


def swizzle(data, width, rows, unit, log2):
    out = bytearray(swizzled_size(width, rows, log2))
    for a, b in _places(width, rows, unit, log2):
        out[b:b + unit] = data[a:a + unit]
    return bytes(out)


def unswizzle(data, width, rows, unit, log2):
    out = bytearray(width * rows)
    for a, b in _places(width, rows, unit, log2):
        out[a:a + unit] = data[b:b + unit]
    return bytes(out)


def bc(img, kind):
    """An RGBA picture (sides a multiple of 4) as BC1 or BC3 blocks in rows"""
    f = io.BytesIO()
    img.save(f, 'DDS', pixel_format={1: 'DXT1', 3: 'DXT5'}[kind])
    return f.getvalue()[128:]


def _astc_block(px):
    """30 RGBA texels (6x5) -> 16 bytes. Two end colours; grey and opaque blocks get 4 steps between them, others 2."""
    opaque, grey = all(p[3] == 255 for p in px), all(p[0] == p[1] == p[2] for p in px)
    used = (0, 3) if grey else (0, 1, 2) if opaque else (0, 1, 2, 3)
    axis = [max(p[c] for p in px) - min(p[c] for p in px) for c in used]
    main = max(range(len(used)), key=lambda i: axis[i])
    mean = [sum(p[c] for p in px) / 30 for c in used]
    d = [sum((p[used[main]] - mean[main]) * (p[c] - mean[i]) for p in px) for i, c in enumerate(used)]
    along = [sum((p[c] - mean[i]) * d[i] for i, c in enumerate(used)) for p in px]
    lo, hi = px[along.index(min(along))], px[along.index(max(along))]
    if not grey and sum(hi[:3]) < sum(lo[:3]):           # (the other order means something else in the format)
        lo, hi = hi, lo
    if grey and not opaque:                              # black, white and clear in one block: shade and clearness by themselves
        shade = [p[0] for p in px if p[3] > 127] or [px[0][0]]
        two = (min(shade), max(shade), min(p[3] for p in px), max(p[3] for p in px))
        pick = [(int(p[0] * 2 > two[0] + two[1]), int(p[3] * 2 > two[2] + two[3])) for p in px]
        off = sum((two[2 + a] - p[3]) ** 2 + (two[c] - p[0]) ** 2 * p[3] // 255 for p, (c, a) in zip(px, pick))
        n = sum((hi[c] - lo[c]) ** 2 for c in used)
        step = [round(3 * min(1, max(0, sum((p[c] - lo[c]) * (hi[c] - lo[c]) for c in used) / n)) if n else 0) / 3 for p in px]
        if off < sum((lo[3] + t * (hi[3] - lo[3]) - p[3]) ** 2 + (lo[0] + t * (hi[0] - lo[0]) - p[0]) ** 2 * p[3] // 255 for p, t in zip(px, step)):
            bits = 353 | 1 << 10 | 4 << 13 | 3 << 66
            for i, x in enumerate(two):
                bits |= x << 17 + 8 * i
            for i, (c, a) in enumerate(pick):
                bits |= c << 127 - 2 * i | a << 126 - 2 * i
            return bits.to_bytes(16, 'little')
    steps = 2 if len(used) == 4 else 4
    v = [hi[c] - lo[c] for c in used]
    n = sum(x * x for x in v)
    bits = (353 if steps == 2 else 354) | {2: 4, 3: 8, 4: 12}[len(used)] << 13
    at = 17
    for c in used:
        bits |= lo[c] << at | hi[c] << at + 8
        at += 16
    wide = 1 if steps == 2 else 2
    for i, p in enumerate(px):
        t = sum((p[c] - lo[c]) * v[k] for k, c in enumerate(used)) / n if n else 0
        w = min(steps - 1, max(0, int(t * (steps - 1) + .5)))
        for b in range(wide):
            bits |= (w >> b & 1) << 127 - (i * wide + b)
    return bits.to_bytes(16, 'little')


def astc6x5(img):
    w, h = img.size
    px = img.load()
    return b''.join(_astc_block([px[min(x + i, w - 1), min(y + j, h - 1)] for j in range(5) for i in range(6)])
                    for y in range(0, h, 5) for x in range(0, w, 6))


# ------------------------------------------------------------------------------------------------------------------ BNTX
ASTC6X5_SRGB = 0x3006
PAGE = 0x1000


def _name(d, at):
    p = struct.unpack_from('<Q', d, at)[0]
    return d[p + 2:p + 2 + struct.unpack_from('<H', d, p)[0]].decode()


def _bit(s, i):                                          # a name's bits, from the end of its last letter
    return s[len(s) - 1 - i // 8] >> i % 8 & 1 if i >= 0 and i // 8 < len(s) else 0


def _tree(names):
    """The name tree of a _DIC block: [(bit, left, right)], entry 0 the root, entry i + 1 the name i"""
    names = [b''] + [n.encode() for n in names]
    nodes = [[-1, 0, 0]]

    def walk(s, stop=1 << 30):
        last, at = 0, nodes[0][1]
        while nodes[at][0] > nodes[last][0] and nodes[at][0] < stop:
            last, at = at, nodes[at][1 + _bit(s, nodes[at][0])]
        return last, at
    for i in range(1, len(names)):
        s = names[i]
        other = names[walk(s)[1]]
        b = next(k for k in range(8 * max(len(s), len(other)) + 8) if _bit(s, k) != _bit(other, k))
        last, at = walk(s, b)
        side = _bit(s, b)
        nodes.append([b, at, i] if side else [b, i, at])
        nodes[last][1 if last == 0 else 1 + _bit(s, nodes[last][0])] = i
    return nodes


def bntx_names(d):
    n, arr = struct.unpack_from('<I', d, 0x24)[0], struct.unpack_from('<Q', d, 0x28)[0]
    return [_name(d, p + 0x60) for p in struct.unpack_from('<%dQ' % n, d, arr)]


def bntx_add(d, pictures):
    """pictures: [(new name, name of a picture of the container whose kind it takes (ASTC 6x5), RGBA picture)] -> the
    container with them. What was there keeps its place; the new entries lie before the pixels, which move up by whole pages."""
    from PIL import Image
    n = struct.unpack_from('<I', d, 0x24)[0]
    arr, pixels, _ = struct.unpack_from('<QQQ', d, 0x28)
    infos = list(struct.unpack_from('<%dQ' % n, d, arr))
    names = [_name(d, p + 0x60) for p in infos]
    rlt = struct.unpack_from('<I', d, 0x18)[0]
    sections = struct.unpack_from('<I', d, rlt + 8)[0]
    if d[:4] != b'BNTX' or d[rlt:rlt + 4] != b'_RLT' or sections != 2:
        raise ValueError('not a texture container of the kind this game uses')
    heads = [list(struct.unpack_from('<QIIII', d, rlt + 16 + 24 * i)) for i in range(2)]
    first = rlt + 16 + 48
    entries = [[d[first + 8 * i:first + 8 * i + 8] for i in range(h[3], h[3] + h[4])] for h in heads]
    head, tail = bytearray(d[:pixels]), bytearray(d[pixels:rlt])
    head += bytes(-len(head) % 8)
    added = []
    for name, like, img in pictures:
        if name in names:
            raise ValueError('there is a picture %s already' % name)
        src = infos[names.index(like)]
        size = struct.unpack_from('<I', d, src + 4)[0]
        mips, fmt, w, h = struct.unpack_from('<H', d, src + 0x16)[0], *struct.unpack_from('<I', d, src + 0x1c), *struct.unpack_from('<II', d, src + 0x24)
        if fmt != ASTC6X5_SRGB:
            raise ValueError('%s is not in the format this can write' % like)
        log2 = struct.unpack_from('<I', d, src + 0x34)[0] & 7
        tail += bytes(-(pixels + len(tail)) % 512)
        where, start = [], len(tail)
        img = img.convert('RGBA')
        for m in range(mips):
            mw, mh = max(1, w >> m), max(1, h >> m)
            bw, bh = (mw + 5) // 6, (mh + 4) // 5
            where.append(pixels + len(tail))             # (moved with the rest below)
            tail += swizzle(astc6x5(img.resize((mw, mh), Image.LANCZOS)), bw * 16, bh, 16, block_log2(bh, log2))
        text = len(head)
        raw = name.encode()
        head += struct.pack('<H', len(raw)) + raw + b'\0'
        head += bytes(-len(head) % 8)
        at, info = len(head), bytearray(d[src:src + size])
        struct.pack_into('<I', info, 0x50, len(tail) - start)
        struct.pack_into('<Q', info, 0x60, text)
        for p in (0x70, 0x80, 0x88):                     # pointers into the entry itself
            struct.pack_into('<Q', info, p, struct.unpack_from('<Q', info, p)[0] - src + at)
        struct.pack_into('<%dQ' % mips, info, struct.unpack_from('<Q', info, 0x70)[0] - at, *where)
        head += info
        added.append((at, mips))
        infos.append(at)
        names.append(name)
    order = sorted(range(len(names)), key=lambda i: names[i].encode())       # (the list is in name order)
    infos, names = [infos[i] for i in order], [names[i] for i in order]
    new_arr = len(head)
    head += struct.pack('<%dQ' % len(infos), *infos)
    new_dic = len(head)
    head += b'_DIC' + struct.pack('<I', len(infos))
    for i, (bit, a, b) in enumerate(_tree(names)):
        # (the root's text is the empty name the container already has)
        text = struct.unpack_from('<Q', head, infos[i - 1] + 0x60)[0] if i else struct.unpack_from('<Q', d, struct.unpack_from('<Q', d, 0x38)[0] + 16)[0]
        head += struct.pack('<iHHQ', bit, a, b, text)
    move = (len(head) - pixels + PAGE - 1) // PAGE * PAGE
    head += bytes(pixels + move - len(head))
    struct.pack_into('<I', head, 0x24, len(infos))
    struct.pack_into('<QQQ', head, 0x28, new_arr, pixels + move, new_dic)
    for p in infos:
        mips, at = struct.unpack_from('<H', head, p + 0x16)[0], struct.unpack_from('<Q', head, p + 0x70)[0]
        struct.pack_into('<%dQ' % mips, head, at, *(x + move for x in struct.unpack_from('<%dQ' % mips, head, at)))
    struct.pack_into('<Q', tail, 8, len(tail))           # the pixel block's own size
    near, far = entries
    full = len(infos) // 255
    if full:
        near.append(struct.pack('<IHBB', new_arr, full, 255, 0))
    if len(infos) % 255:
        near.append(struct.pack('<IHBB', new_arr + full * 255 * 8, 1, len(infos) % 255, 0))
    near.append(struct.pack('<IHBB', new_dic + 16, len(infos) + 1, 1, 1))
    for at, mips in added:
        near += [struct.pack('<IHBB', at + 0x60, 1, 3, 0), struct.pack('<IHBB', at + 0x80, 1, 2, 0)]
        far.append(struct.pack('<IHBB', struct.unpack_from('<Q', head, at + 0x70)[0], 1, mips, 0))
    for e in (near, far):
        e.sort(key=lambda x: struct.unpack_from('<I', x)[0])
    out = head + tail
    out += bytes(-len(out) % PAGE)
    end = len(out)
    out += b'_RLT' + struct.pack('<III', end, 2, 0)
    out += struct.pack('<QIIII', 0, 0, pixels + move - (pixels - heads[0][2]) % 0x1000, 0, len(near))
    out += struct.pack('<QIIII', 0, pixels + move, end - pixels - move, len(near), len(far))
    out += b''.join(near + far)
    struct.pack_into('<II', out, 0x18, end, len(out))
    return bytes(out)
