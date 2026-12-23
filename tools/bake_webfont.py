# makes the small font files docs/index.html uses, from the same fonts as the app.
# only keeps the characters the page needs. run it from the repo folder.
import struct

CHARS = [chr(c) for c in range(32, 127)] + list("’“”…")


def bake(src, out):
    d = open(src, "rb").read()
    tables = {}
    for i in range(struct.unpack_from(">H", d, 4)[0]):
        tag, _, off, size = struct.unpack_from(">4sLLL", d, 12 + i * 16)
        tables[tag.decode()] = d[off:off + size]

    head, hhea, maxp = (bytearray(tables[t]) for t in ("head", "hhea", "maxp"))
    count = struct.unpack_from(">H", maxp, 4)[0]
    long_loca = struct.unpack_from(">h", head, 50)[0]
    loca = struct.unpack(">%dL" % (count + 1), tables["loca"][:4 * count + 4]) if long_loca else \
        [2 * v for v in struct.unpack(">%dH" % (count + 1), tables["loca"][:2 * count + 2])]
    widths = struct.unpack_from(">H", hhea, 34)[0]

    # character -> glyph, from the format 4 or 12 table
    cmap, glyph_of = tables["cmap"], {}
    for i in range(struct.unpack_from(">H", cmap, 2)[0]):
        at = struct.unpack_from(">HHL", cmap, 4 + i * 8)[2]
        if struct.unpack_from(">H", cmap, at)[0] == 12:
            for g in range(struct.unpack_from(">L", cmap, at + 12)[0]):
                a, b, first = struct.unpack_from(">LLL", cmap, at + 16 + g * 12)
                for c in CHARS:
                    if a <= ord(c) <= b:
                        glyph_of[c] = first + ord(c) - a
        elif struct.unpack_from(">H", cmap, at)[0] == 4:
            n = struct.unpack_from(">H", cmap, at + 6)[0] // 2
            for s in range(n):
                end = struct.unpack_from(">H", cmap, at + 14 + s * 2)[0]
                start = struct.unpack_from(">H", cmap, at + 16 + (n + s) * 2)[0]
                delta = struct.unpack_from(">H", cmap, at + 16 + (2 * n + s) * 2)[0]
                where = at + 16 + (3 * n + s) * 2
                offset = struct.unpack_from(">H", cmap, where)[0]
                for c in CHARS:
                    if start <= ord(c) <= end and c not in glyph_of:
                        g = ord(c)
                        if offset:
                            g = struct.unpack_from(">H", cmap, where + offset + (g - start) * 2)[0]
                        glyph_of[c] = (g + delta) & 0xFFFF

    # the glyphs to keep, plus any that others are built from
    keep = [0] + sorted(set(glyph_of.values()) - {0})
    outlines = {}

    def parts(g):
        o, at = tables["glyf"][loca[g]:loca[g + 1]], 10
        if len(o) and struct.unpack_from(">h", o)[0] < 0:
            while True:
                flags, other = struct.unpack_from(">HH", o, at)
                yield at + 2, other
                at += 4 + (4 if flags & 1 else 2) + (2 if flags & 8 else 4 if flags & 64 else 8 if flags & 128 else 0)
                if not flags & 32:
                    break

    for g in keep:
        for _, other in parts(g):
            if other not in keep:
                keep.append(other)
    for g in keep:
        o = bytearray(tables["glyf"][loca[g]:loca[g + 1]])
        for at, other in parts(g):
            struct.pack_into(">H", o, at, keep.index(other))
        outlines[g] = bytes(o) + b"\0" * (-len(o) % 4)

    glyf, new_loca, hmtx = b"", [0], b""
    for g in keep:
        glyf += outlines[g]
        new_loca.append(len(glyf))
        if g < widths:
            hmtx += tables["hmtx"][g * 4:g * 4 + 4]
        else:
            hmtx += tables["hmtx"][widths * 4 - 4:widths * 4 - 2] + tables["hmtx"][widths * 4 + (g - widths) * 2:][:2]
    struct.pack_into(">h", head, 50, 1)
    struct.pack_into(">H", hhea, 34, len(keep))
    struct.pack_into(">H", maxp, 4, len(keep))

    # one segment for each character
    segs = [(ord(c), (keep.index(glyph_of[c]) - ord(c)) & 0xFFFF) for c in sorted(glyph_of)] + [(0xFFFF, 1)]
    n, top = len(segs), 1
    while top * 2 <= len(segs):
        top *= 2
    body = struct.pack(">HHHH", n * 2, top * 2, top.bit_length() - 1, (n - top) * 2)
    body += b"".join(struct.pack(">H", c) for c, _ in segs) + b"\0\0"
    body += b"".join(struct.pack(">H", c) for c, _ in segs) + b"".join(struct.pack(">H", x) for _, x in segs)
    body += b"\0\0" * n
    sub = struct.pack(">HHH", 4, len(body) + 6, 0) + body
    new_cmap = struct.pack(">HHHHL", 0, 1, 3, 1, 12) + sub

    done = {
        "OS/2": tables["OS/2"], "cmap": new_cmap, "glyf": glyf, "head": bytes(head), "hhea": bytes(hhea),
        "hmtx": hmtx, "loca": struct.pack(">%dL" % len(new_loca), *new_loca), "maxp": bytes(maxp),
        "name": tables["name"], "post": struct.pack(">L", 0x30000) + tables["post"][4:32],
    }
    n, top = len(done), 8
    out_dir, out_data = struct.pack(">LHHHH", 0x10000, n, top * 16, 3, (n - top) * 16), b""
    for tag, t in sorted(done.items()):
        padded = t + b"\0" * (-len(t) % 4)
        total = sum(struct.unpack(">%dL" % (len(padded) // 4), padded)) & 0xFFFFFFFF
        out_dir += struct.pack(">4sLLL", tag.encode(), total, 12 + n * 16 + len(out_data), len(t))
        out_data += padded
    open(out, "wb").write(out_dir + out_data)
    print(out, len(out_dir + out_data), "bytes,", len(keep), "glyphs,", len(glyph_of), "characters")


for weight in ("Medium", "ExtraBold"):
    bake("tools/fonts/MPLUSRounded1c-%s.ttf" % weight, "docs/font-%s.ttf" % weight.lower())
