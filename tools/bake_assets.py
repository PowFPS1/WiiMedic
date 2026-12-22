"""Bakes the font, icons and controller drawings into source/assets.bin.

Only needed when the art changes. The baked files are kept in the repo, so
building WiiMedic doesn't need Python.

    pip install pillow
    put MPLUSRounded1c-Medium/Bold/ExtraBold.ttf in tools/fonts
    python tools/bake_assets.py
"""
import math, os, re
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SS = 8  # draw this many times bigger, then shrink for smooth edges

blob = bytearray()
textures = []  # name, w, h, offset


def add(name, img):
    """Store an 'L' image as a GX I4 texture (8x8 tiles, 4 bits a pixel)."""
    w, h = (img.width + 7) & ~7, (img.height + 7) & ~7
    page = Image.new("L", (w, h), 0)
    page.paste(img, (0, 0))
    px = page.load()
    while len(blob) % 32:
        blob.append(0)
    textures.append((name, w, h, len(blob)))
    for ty in range(0, h, 8):
        for tx in range(0, w, 8):
            for y in range(8):
                for x in range(0, 8, 2):
                    a = (px[tx + x, ty + y] + 8) // 17
                    b = (px[tx + x + 1, ty + y] + 8) // 17
                    blob.append(a << 4 | b)


# ---------------------------------------------------------------- shapes
class Canvas:
    def __init__(self, w, h, scale=1.0, ox=0.0, oy=0.0):
        self.size = (w, h)
        self.k, self.ox, self.oy = scale * SS, ox, oy
        self.img = Image.new("L", (w * SS, h * SS), 0)
        self.d = ImageDraw.Draw(self.img)

    def p(self, pt):
        return ((pt[0] + self.ox) * self.k, (pt[1] + self.oy) * self.k)

    def dot(self, pt, width, c=255):
        x, y = self.p(pt)
        r = width * self.k / 2
        self.d.ellipse((x - r, y - r, x + r, y + r), fill=c)

    def stroke(self, pts, width, c=255):
        for a, b in zip(pts, pts[1:]):
            self.d.line([self.p(a), self.p(b)], fill=c, width=round(width * self.k))
        for a in pts:
            self.dot(a, width, c)

    def fill(self, pts, c=255):
        self.d.polygon([self.p(a) for a in pts], fill=c)

    def done(self):
        return self.img.resize(self.size, Image.LANCZOS)


def path(d):
    """Flatten a small subset of SVG paths into lists of points."""
    out, cur, x, y, cmd = [], [], 0.0, 0.0, None
    tok = re.findall(r"[A-Za-z]|-?\d*\.?\d+", d)
    i = 0

    def num():
        nonlocal i
        i += 1
        return float(tok[i - 1])

    while i < len(tok):
        if tok[i].isalpha():
            cmd = tok[i]
            i += 1
        rel = cmd.islower()
        c = cmd.lower()
        bx, by = (x, y) if rel else (0.0, 0.0)
        if c == "m":
            if cur:
                out.append(cur)
            x, y = bx + num(), by + num()
            cur = [(x, y)]
            cmd = "l" if rel else "L"
        elif c == "l":
            x, y = bx + num(), by + num()
            cur.append((x, y))
        elif c == "h":
            x = bx + num()
            cur.append((x, y))
        elif c == "v":
            y = by + num()
            cur.append((x, y))
        elif c == "c":
            q = [(bx + num(), by + num()) for _ in range(3)]
            x0, y0 = x, y
            for s in range(1, 25):
                t = s / 24
                u = 1 - t
                cur.append(tuple(u**3 * a + 3*u*u*t * b + 3*u*t*t * e + t**3 * f
                                 for a, b, e, f in zip((x0, y0), *q)))
            x, y = q[2]
        elif c == "z":
            cur.append(cur[0])
            x, y = cur[0]
        else:
            raise ValueError(cmd)
    out.append(cur)
    return out


def rrect(x, y, w, h, r):
    pts = []
    for cx, cy, a in ((x+w-r, y+r, -90), (x+w-r, y+h-r, 0), (x+r, y+h-r, 90), (x+r, y+r, 180)):
        for s in range(9):
            t = math.radians(a + s * 90 / 8)
            pts.append((cx + r * math.cos(t), cy + r * math.sin(t)))
    return pts + pts[:1]


def icon(name, size, strokes, width, dots=()):
    c = Canvas(size, size, size / 64)
    for s in strokes:
        for pts in (path(s) if isinstance(s, str) else [s]):
            c.stroke(pts, width)
    for x, y, w in dots:
        c.dot((x, y), w)
    add(name, c.done())


# the icons, same shapes as the mock
icon("ICON_SYSTEM", 64, [rrect(21, 6, 22, 46, 4), "M14 58h36M28 16v18"], 5, [(36, 43, 7)])
icon("ICON_NAND", 64, [rrect(15, 15, 34, 34, 6),
     "M24 15V6M40 15V6M24 58v-9M40 58v-9M15 24H6M15 40H6M58 24h-9M58 40h-9"], 5)
icon("ICON_IOS", 64, ["M32 7l24 12-24 12L8 19zM8 32l24 12 24-12M8 45l24 12 24-12"], 5)
icon("ICON_STORAGE", 64, ["M14 8h26l10 11v37H14zM24 9v11M33 9v11"], 5)
icon("ICON_PADS", 64, ["M18 18h28c9 0 12 28 6 30c-5 2-8-9-12-9H24c-4 0-7 11-12 9c-6-2-3-30 6-30z",
                       "M22 24v9M17.5 28.5h9"], 5, [(43, 28, 6)])
icon("ICON_NET", 64, ["M7 26c14-14 36-14 50 0M17 37c9-8 21-8 30 0"], 5, [(32, 49, 7)])

c = Canvas(128, 128, 2)
cross = path("M23 6h18v17h17v18H41v17H23V41H6V23h17z")[0]
c.fill(cross); c.stroke(cross, 5)
add("CROSS", c.done())
icon("CROSS_PULSE", 128, ["M8 33h14l5-11 8 22 5-11h16"], 4)

# pointer: the cross again, with an outline
for name, grow in (("POINTER_EDGE", 9), ("POINTER", 2)):
    c = Canvas(40, 40, 1, 4, 4)
    p = path("M12 3h8v9h9v8h-9v9h-8v-9H3v-8h9z")[0]
    c.fill(p); c.stroke(p, grow)
    add(name, c.done())

# status marks
c = Canvas(32, 32, 32 / 30); c.stroke(path("M8 15.5l5 5L22 10.5")[0], 4); add("TICK", c.done())
c = Canvas(32, 32, 32 / 30); p = path("M15 3l12 23H3z")[0]; c.fill(p); c.stroke(p, 3); add("WARN", c.done())
c = Canvas(32, 32, 32 / 30); c.stroke([(15, 11), (15, 18)], 3.4); c.dot((15, 23), 3.8); add("BANG", c.done())
c = Canvas(32, 32, 32 / 30); c.stroke([(10, 10), (20, 20)], 4); c.stroke([(20, 10), (10, 20)], 4); add("X", c.done())

# circles of a few sizes. round corners are cut out of these too
for size in (16, 32, 64, 128):
    c = Canvas(size, size); c.dot((size / 2, size / 2), size); add("DISC%d" % size, c.done())

# soft edged strip for lines. the middle is solid, so plain boxes use it as well
strip = Image.new("L", (16, 16), 255)
ImageDraw.Draw(strip).rectangle((0, 0, 15, 0), fill=0)
ImageDraw.Draw(strip).rectangle((0, 15, 15, 15), fill=0)
add("STRIP", strip)

# GameCube controller body
shell = path("M78 40H322C372 40 392 96 388 160c-2 40-10 66-28 66c-22 0-30-40-48-58c-10-8-24-6-34 2"
             "c-14 12-24 18-38 18H160c-14 0-24-6-38-18c-10-8-24-10-34-2c-18 18-26 58-48 58"
             "c-18 0-26-26-28-66C8 96 28 40 78 40Z")[0]
for name, grow in (("GC_EDGE", 5), ("GC_BODY", 0)):
    c = Canvas(400, 236)
    c.fill(shell)
    if grow:
        c.stroke(shell, grow)
    add(name, c.done())

# ---------------------------------------------------------------- fonts
FONTS = [("FONT_BODY", "Medium", 18), ("FONT_BOLD", "Bold", 18), ("FONT_TITLE", "ExtraBold", 28)]
CHARS = [chr(n) for n in range(32, 127)]
fonts = []
for name, weight, size in FONTS:
    f = ImageFont.truetype(os.path.join(ROOT, "tools", "fonts", "MPLUSRounded1c-%s.ttf" % weight), size)
    asc, desc = f.getmetrics()
    W = 256
    x = y = 1
    row, page, glyphs = 0, Image.new("L", (W, 512), 0), []
    for ch in CHARS:
        l, t, r, b = f.getbbox(ch)
        w, h = max(0, r - l), max(0, b - t)
        if x + w + 2 > W:
            x, y, row = 1, y + row + 2, 0
        if w and h:
            g = Image.new("L", (w, h), 0)
            ImageDraw.Draw(g).text((-l, -t), ch, font=f, fill=255)
            page.paste(g, (x, y))
        glyphs.append((x, y, w, h, l, t, round(f.getlength(ch) * 64)))
        x += w + 2
        row = max(row, h)
    # cap height centre, so text can be lined up by its middle
    _, t, _, b = f.getbbox("H")
    add(name + "_TEX", page.crop((0, 0, W, (y + row + 8) & ~7)))
    fonts.append((name, size, (t + b) / 2, glyphs))

# ---------------------------------------------------------------- output
with open(os.path.join(ROOT, "source", "assets.bin"), "wb") as f:
    f.write(blob)
o = ["// made by tools/bake_assets.py, don't edit by hand", "#ifndef ASSETS_H", "#define ASSETS_H", "",
     "#include <gccore.h>", "", "typedef enum {"]
o += ["    TEX_%s," % t[0] for t in textures] + ["    TEX_COUNT", "} TexId;", "",
     "typedef enum { %s, FONT_COUNT } FontId;" % ", ".join(f[0] for f in fonts), "",
     "typedef struct { u16 w, h; u32 offset; } TexInfo;",
     "// advance is in 1/64 pixels", "typedef struct { u8 x; u16 y; u8 w, h; s8 left, top; u16 advance; } Glyph;",
     "typedef struct { TexId tex; float size, middle; Glyph glyphs[%d]; } Font;" % len(CHARS), "",
     "extern const u8 assets_bin[];", "extern const TexInfo tex_info[TEX_COUNT];",
     "extern const Font fonts[FONT_COUNT];", "", "#endif", ""]
with open(os.path.join(ROOT, "source", "assets.h"), "w", newline="\n") as f:
    f.write("\n".join(o))
o = ["// made by tools/bake_assets.py, don't edit by hand", '#include "assets.h"', "",
     "const TexInfo tex_info[TEX_COUNT] = {"]
o += ["    { %d, %d, %d }, // %s" % (w, h, off, n) for n, w, h, off in textures] + ["};", "",
     "const Font fonts[FONT_COUNT] = {"]
for name, size, mid, glyphs in fonts:
    o.append("    { TEX_%s_TEX, %d, %.1ff, {" % (name, size, mid))
    o += ["        { %s }," % ", ".join(map(str, g)) for g in glyphs]
    o.append("    } },")
o += ["};", ""]
with open(os.path.join(ROOT, "source", "assets.c"), "w", newline="\n") as f:
    f.write("\n".join(o))
print(len(blob), "bytes,", len(textures), "textures")
