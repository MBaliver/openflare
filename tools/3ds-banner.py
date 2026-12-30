#!/usr/bin/env python3
"""3ds-banner.py STRIPS OUT.glb [PREVIEW.gif]: the HOME Menu's banner as a scene, for 3ds-cgfx.py.

Layers that always face the viewer, with the 3D slider's depth between them: a night with a moon and pines; the hunter, his sword on
fire, and his dog, both moving; sparks; the name. The hunter and the dog are the game's own (STRIPS: what 3ds-meta.py took from the
player's copy with sfanim, over black and over white); the rest is drawn here. Needs Pillow, numpy and rsvg-convert."""
import io, json, math, random, re, struct, subprocess, sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter

strips, OUT, root = Path(sys.argv[1]), sys.argv[2], Path(__file__).resolve().parent.parent
CAM_Z, CAM_Y, TAN = 44.786, 1.0, math.tan(math.radians(15))    # the menu's camera
FRAMES = 216            # the loop, at 60 a second
K = 4                   # drawn this many times as large


def unit(z): return (CAM_Z - z) * TAN / 120      # a pixel of the upper screen, at that depth


def shown(x, y):        # the menu cuts a banner outside of an ellipse (measured on a New 2DS XL, a margin kept)
    return (x / 200) ** 2 + (y / 106) ** 2 < 1


def four(im):           # RGBA4, the menu's format for soft edges: spread the error instead of stripes
    a = np.asarray(im.convert('RGBA')).astype(float)
    bayer = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) / 16 - 15 / 32
    t = np.tile(bayer, (a.shape[0] // 4 + 1, a.shape[1] // 4 + 1))[:a.shape[0], :a.shape[1], None]
    b = np.clip(np.round(a / 17 + t * (a > 0) * (a < 255)), 0, 15) * 17
    return Image.fromarray(b.astype('uint8'), 'RGBA')


def cells(name, facing):    # a strip's frames with their transparency, from the two backgrounds
    b, w = (np.asarray(Image.open(strips / f'{name}_{c}.png').convert('RGB')).astype(float) for c in ('black', 'white'))
    for f in range(b.shape[1] // 160):
        s = slice(facing * 160, facing * 160 + 159), slice(f * 160, f * 160 + 159)
        a = np.clip(255 - (w[s] - b[s]).max(2), 0, 255)
        c = (b[s] * 255 / np.maximum(a, 1)[..., None] * 1.25).clip(0, 255)     # lighter: the night behind them is dark
        yield Image.fromarray(np.dstack([c, a]).astype('uint8'), 'RGBA')


def night():
    W, H = 250, 158
    rnd, cx, cy, R = random.Random(11), 125, 76, 73
    im = Image.new('RGBA', (W * K, H * K), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    y, x = np.mgrid[0:H * K, 0:W * K] / K
    r = np.hypot(x - cx, y - cy) / R
    t = np.clip(np.hypot(x - cx - 16, y - cy + 22) / (R * 1.5), 0, 1)[..., None]       # lit from its upper right
    face = np.array([150, 196, 240]) * (1 - t) ** 1.5 + np.array([26, 54, 122]) * (1 - (1 - t) ** 1.5)
    for _ in range(26):     # its seas
        a, q, s = rnd.random() * 6.283, R * rnd.random() ** .5, rnd.uniform(5, 18)
        m = np.exp(-((x - cx - q * math.cos(a)) ** 2 + (1.25 * (y - cy - q * math.sin(a))) ** 2) / s ** 2)[..., None]
        face = face * (1 - .20 * m)
    face = np.where((r > .965)[..., None], np.array([196, 224, 255]) * .85, face)
    disc = np.where(r < 1, 255, 0)
    im = Image.fromarray(np.dstack([face.clip(0, 255), disc]).astype('uint8'), 'RGBA')
    ring = Image.new('RGBA', im.size, (0, 0, 0, 0))
    ImageDraw.Draw(ring).ellipse([(cx - R - 2.5) * K, (cy - R - 2.5) * K, (cx + R + 2.5) * K, (cy + R + 2.5) * K], fill=(10, 16, 34, 255))
    im = Image.alpha_composite(ring, im); d = ImageDraw.Draw(im)

    def pine(px, base, h, c, rim):
        w = h * .36; n = 7
        d.rectangle([(px - 1.6) * K, (base - h * .2) * K, (px + 1.6) * K, base * K], fill=c)
        for fill, dx in ((rim, .9), (c, 0)):
            for i in range(n):
                top, low, half = base - h + h * .86 * i / n, base - h + h * .86 * (i + 1.7) / n, w * (.24 + .76 * (i + 1) / n) * rnd2[i]
                pts = [(px + dx, top)]
                for k in range(7):
                    f = -1 + 2 * k / 6
                    pts.append((px + dx + half * f, low - (2.6 if k % 2 else 0) - abs(f) * -1.5))
                d.polygon([(a * K, min(b, base) * K) for a, b in pts], fill=fill)
    for px, base, h, near in ((38, 130, 66, 0), (212, 130, 70, 0), (62, 132, 50, 0), (190, 132, 52, 0), (20, 134, 78, 1), (231, 134, 84, 1), (50, 136, 58, 1), (203, 136, 60, 1)):
        rnd2 = [rnd.uniform(.86, 1.12) for _ in range(9)]
        pine(px, base, h, (12, 22, 38, 255) if near else (24, 42, 72, 255), (58, 92, 140, 255) if near else (52, 84, 132, 255))
    # the ground, with grass on its edge
    def rise(px): return 131 - 7 * math.cos((px - cx) / W * math.pi) + 1.2 * math.sin(px * .21)
    edge = [(px, rise(px)) for px in range(5, W - 4)]
    under = [(px, 134 + 21 * math.sqrt(max(0, 1 - ((px - cx) / 121) ** 2))) for px in range(W - 5, 4, -1)]
    d.polygon([(a * K, b * K) for a, b in edge + under], fill=(14, 22, 30, 255))
    for px in range(7, W - 7, 2):
        g = rnd.uniform(2, 6)
        d.polygon([((px - 1.1) * K, (rise(px) + 2) * K), ((px + rnd.uniform(-1.6, 1.6)) * K, (rise(px) - g) * K), ((px + 1.1) * K, (rise(px) + 2) * K)], fill=(14, 22, 30, 255))
    fire = np.asarray(im).astype(float)     # the sword's light on the grass
    m = (np.exp(-((x - 152) / 44) ** 2 - ((y - 137) / 9) ** 2) * (y > 124) * (fire[..., 0] < 40))[..., None]
    fire[..., :3] = (fire[..., :3] + m * np.array([120, 58, 14])).clip(0, 255)
    im = Image.fromarray(fire.astype('uint8'), 'RGBA').resize((W, H), Image.LANCZOS)
    im.putalpha(im.getchannel('A').point(lambda a: 255 if a >= 128 else 0))
    return im


def name():
    svg = re.search(r'<svg class="word".*?</svg>', (root / 'site/index.html').read_text(), re.S).group(0)
    svg = svg.replace('<svg class="word"', '<svg xmlns="http://www.w3.org/2000/svg" fill="#fff"')
    w = 214 * K
    word = Image.open(io.BytesIO(subprocess.run(['rsvg-convert', '-w', str(w)], input=svg.encode(), stdout=subprocess.PIPE, check=True).stdout)).getchannel('A')
    m = Image.new('L', (w + 14 * K, word.height + 14 * K)); m.paste(word, (7 * K, 6 * K))
    def grown(n): return m.filter(ImageFilter.GaussianBlur(n * K / 2)).point(lambda v: min(255, v * 9))
    h = m.height
    face = Image.new('RGB', m.size)
    for y in range(h):          # gold: light, then bronze, with a line of light where they meet
        t = y / h
        a, b, s = ((255, 250, 214), (246, 200, 96), t / .5) if t < .5 else ((255, 226, 138), (164, 84, 22), (t - .5) / .5)
        ImageDraw.Draw(face).line([(0, y), (m.width, y)], fill=tuple(round(p + (q - p) * min(1, s)) for p, q in zip(a, b)))
    soft = m.filter(ImageFilter.GaussianBlur(.8 * K)); o = round(.7 * K)
    lit, dim = ImageChops.subtract(soft, ImageChops.offset(soft, o, o)), ImageChops.subtract(soft, ImageChops.offset(soft, -o, -o))
    face = Image.composite(Image.new('RGB', m.size, (255, 255, 244)), face, lit.point(lambda v: min(255, v * 2)))
    face = Image.composite(Image.new('RGB', m.size, (92, 36, 10)), face, dim.point(lambda v: min(220, v * 2)))
    im = Image.new('RGBA', m.size, (0, 0, 0, 0))
    drop = ImageChops.offset(grown(2.6), 0, round(1.6 * K))
    im.paste((10, 8, 16, 255), (0, 0), ImageChops.lighter(grown(2.6), drop))
    im.paste((120, 44, 12, 255), (0, 0), grown(1.1))
    im.paste(face, (0, 0), m)
    im = im.resize((im.width // K, im.height // K), Image.LANCZOS)
    im.putalpha(im.getchannel('A').point(lambda a: 255 if a >= 128 else 0))
    return im.crop(im.getbbox())


class Glb:
    def __init__(s):
        s.bin = bytearray()
        s.j = {
            "asset": {"version": "2.0"},
            "scene": 0,
            "scenes": [{"nodes": []}],
            "nodes": [],
            "meshes": [],
            "materials": [],
            "textures": [],
            "images": [],
            # Bilinear filtering (9729 = LINEAR), CLAMP_TO_EDGE (33071)
            "samplers": [{"magFilter": 9729, "minFilter": 9729, "wrapS": 33071, "wrapT": 33071}],
            "accessors": [],
            "bufferViews": [],
            "buffers": [],
            "animations": [],
        }

    def view(s, data, target=None):
        while len(s.bin) % 4:
            s.bin.append(0)
        bv = {"buffer": 0, "byteOffset": len(s.bin), "byteLength": len(data)}
        if target:
            bv["target"] = target
        s.bin += data
        s.j["bufferViews"].append(bv)
        return len(s.j["bufferViews"]) - 1

    def acc(s, vals, typ, comp=5126, target=None):
        n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[typ]
        flat = [v for t in vals for v in (t if n > 1 else (t,))]
        fmt = {5126: "f", 5123: "H"}[comp]
        a = {
            "bufferView": s.view(struct.pack(f"<{len(flat)}{fmt}", *flat), target),
            "componentType": comp,
            "count": len(vals),
            "type": typ,
        }
        if typ == "VEC3" or (typ == "SCALAR" and comp == 5126):
            cols = list(zip(*vals)) if n > 1 else [vals]
            a["min"] = [min(c) for c in cols]
            a["max"] = [max(c) for c in cols]
        s.j["accessors"].append(a)
        return len(s.j["accessors"]) - 1

    def image(s, im, name):
        b = io.BytesIO()
        im.save(b, "PNG")
        s.j["images"].append({"name": name, "mimeType": "image/png", "bufferView": s.view(b.getvalue())})
        s.j["textures"].append({"source": len(s.j["images"]) - 1, "sampler": 0})
        return len(s.j["textures"]) - 1

    def material(s, name, tex, alpha_mode="MASK"):
        m = {
            "name": name,
            "doubleSided": False,
            "pbrMetallicRoughness": {
                "baseColorTexture": {"index": tex},
                "metallicFactor": 0,
                "roughnessFactor": 1.0,
            },
        }
        if alpha_mode == "MASK":
            m["alphaMode"] = "MASK"
            m["alphaCutoff"] = 0.5
        elif alpha_mode == "BLEND":
            m["alphaMode"] = "BLEND"
        s.j["materials"].append(m)
        return len(s.j["materials"]) - 1

    def mesh(s, pos, nrm, uv, idx, mat, name=None, col=None):
        cols = col if col is not None else [(1.0, 1.0, 1.0, 1.0)] * len(pos)
        attrs = {
            "POSITION": s.acc(pos, "VEC3", 5126, 34962),
            "NORMAL": s.acc(nrm, "VEC3", 5126, 34962),
            "TEXCOORD_0": s.acc(uv, "VEC2", 5126, 34962),
            "COLOR_0": s.acc(cols, "VEC4", 5126, 34962),
        }
        s.j["meshes"].append({
            "primitives": [{
                "attributes": attrs,
                "indices": s.acc(idx, "SCALAR", 5123, 34963),
                "material": mat,
            }],
            "name": name or s.j["materials"][mat]["name"],
        })
        return len(s.j["meshes"]) - 1

    def node(s, name, mesh=None, t=(0, 0, 0)):
        n = {"name": name, "translation": list(t)}
        if mesh is not None:
            n["mesh"] = mesh
        s.j["nodes"].append(n)
        i = len(s.j["nodes"]) - 1
        s.j["scenes"][0]["nodes"].append(i)
        return i

    def anim_translation(s, name, node_idx, times, positions):
        in_acc = s.acc(times, "SCALAR", 5126, None)
        out_acc = s.acc(positions, "VEC3", 5126, None)
        s.j["animations"].append({
            "name": name,
            "samplers": [{"input": in_acc, "output": out_acc, "interpolation": "LINEAR"}],
            "channels": [{"sampler": 0, "target": {"node": node_idx, "path": "translation"}}],
        })

    def save(s, path):
        while len(s.bin) % 4:
            s.bin.append(0)
        s.j["buffers"] = [{"byteLength": len(s.bin)}]
        for k in [k for k, v in s.j.items() if v == []]:
            del s.j[k]
        js = json.dumps(s.j).encode()
        while len(js) % 4:
            js += b" "
        body = (
            struct.pack("<II", len(js), 0x4E4F534A)
            + js
            + struct.pack("<II", len(s.bin), 0x004E4942)
            + bytes(s.bin)
        )
        with open(path, "wb") as f:
            f.write(struct.pack("<III", 0x46546C67, 2, 12 + len(body)) + body)


g, layers = Glb(), []       # layers, for the preview: z, picture, left, top, width, height, position of a frame


def sheet(ident, ims, mode):    # pictures of one size on one texture; gives its material and the rectangle of each
    w, h, n = ims[0].width + 2, ims[0].height + 2, len(ims)
    p2 = lambda v: next(p for p in (8, 16, 32, 64, 128, 256) if p >= v)
    tw, th = min(((p2(c * w), p2(-(-n // c) * h)) for c in range(1, n + 1) if c * w <= 256 and -(-n // c) * h <= 256), key=lambda s: s[0] * s[1])
    t = Image.new('RGBA', (tw, th), (0, 0, 0, 0)); at = []
    for i, im in enumerate(ims):
        x, y = i % (tw // w) * w + 1, i // (tw // w) * h + 1
        t.paste(im, (x, y)); at.append((x / tw, y / th, (x + im.width) / tw, (y + im.height) / th))
    a = np.asarray(t).astype(float); clear = a[..., 3] == 0     # the colour goes on under the edge, or filtering brings black in
    for _ in range(3):
        near = np.zeros_like(a[..., :3]); k = np.zeros(a.shape[:2])
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            full = np.roll(~clear, (dy, dx), (0, 1)); near += np.roll(a[..., :3], (dy, dx), (0, 1)) * full[..., None]; k += full
        new = clear & (k > 0); a[new, :3] = (near / np.maximum(k, 1)[..., None])[new]; clear &= ~new
    return g.material(ident, g.image(Image.fromarray(a.astype('uint8'), 'RGBA'), ident), alpha_mode=mode), at


def quad(ident, mat, uv, im, x, y, w, z, still=False):  # its middle at x, y pixels from the screen's, w pixels wide
    u, h = unit(z), w * im.height / im.width
    l, r, t, b = (x - w / 2) * u, (x + w / 2) * u, CAM_Y - (y - h / 2) * u, CAM_Y - (y + h / 2) * u
    m = g.mesh([(l, b, z), (r, b, z), (r, t, z), (l, t, z)], [(0., 0., 1.)] * 4, [(uv[0], uv[3]), (uv[2], uv[3]), (uv[2], uv[1]), (uv[0], uv[1])], [0, 1, 2, 0, 2, 3], mat, name=ident)
    return g.node(ident, m), h


AWAY = 400.0


def flip(ident, ims, x, y, w, z, ticks):    # frame after frame: the others wait far above the screen
    n = len(ims); mat, uv = sheet(ident, [four(i) for i in ims], 'BLEND')
    assert FRAMES % (n * ticks) == 0
    for i, im in enumerate(ims):
        node, h = quad(f'{ident}{i}', mat, uv[i], im, x, y, w, z)
        on = lambda f, i=i: (f // ticks) % n == i
        keys = [f for f in range(FRAMES + 1) if f in (0, FRAMES) or on(f) != on(f - 1) or on(f) != on(f + 1)]
        g.anim_translation('COMMON', node, [f / 60 for f in keys], [(0., 0. if on(f % FRAMES) else AWAY, 0.) for f in keys])
        layers.append((z, im, x - w / 2, y - h / 2, w, h, lambda f, on=on: (0, 0) if on(f % FRAMES) else None))


def still(ident, im, x, y, z):
    mat, uv = sheet(ident, [im], 'MASK'); node, h = quad(ident, mat, uv[0], im, x, y, im.width, z)
    layers.append((z, im, x - im.width / 2, y - h / 2, im.width, h, lambda f: (0, 0)))


def crop(ims):      # the same rectangle of all of them; its faintest glow goes
    b = [i.getchannel('A').point(lambda a: a > 24 and 255).getbbox() for i in ims]; b = min(v[0] for v in b), min(v[1] for v in b), max(v[2] for v in b), max(v[3] for v in b)
    return [i.crop(b) for i in ims], b[2] - b[0]


still('night', night(), 0, -21, -2.4)
dog, w = crop(list(cells('dog', 6))[::10]); flip('dog', dog, -62, 15, w * 1.35, -.4, 18)
every = list(cells('hero', 2)); hero, w = crop([every[i * len(every) // 9] for i in range(9)]); print('hunter', hero[0].size, 'dog', dog[0].size); flip('hero', hero, 20, -20, w * 1.75, .8, 6)
spark = Image.new('RGBA', (12, 12)); r = np.hypot(*(np.mgrid[0:12, 0:12] - 5.5)) / 6
spark = Image.fromarray(np.dstack([np.full_like(r, 255), (250 - 150 * r).clip(0, 255), (190 - 230 * r).clip(0, 255), (330 * (1 - r)).clip(0, 255)]).astype('uint8'), 'RGBA')
smat, suv = sheet('spark', [four(spark)], 'BLEND'); rnd = random.Random(5)
for i in range(9):
    x, y, z, size, late, tall, sway = rnd.uniform(22, 84), rnd.uniform(-18, 8), rnd.uniform(.5, 2.6), rnd.uniform(3, 7), round(i * FRAMES / 9), rnd.uniform(48, 74), rnd.uniform(4, 9)
    node, h = quad(f'spark{i}', smat, suv[0], spark, x, y, size, z); u = unit(z); life = 150

    def path(f, x=x, late=late, tall=tall, sway=sway, i=i):
        a = (f - late) % FRAMES
        if a >= life: return None
        t = a / life
        return sway * math.sin(t * 7 + i) + 10 * t, -tall * t ** .8
    keys = sorted({0, FRAMES} | {(late + a) % FRAMES for a in [*range(0, life, 10), life - 1, life, FRAMES - 1]})
    at = [path(f) for f in keys]
    g.anim_translation('COMMON', node, [f / 60 for f in keys], [(p[0] * u, -p[1] * u, 0.) if p else (0., AWAY, 0.) for p in at])
    layers.append((z, spark, x - size / 2, y - h / 2, size, h, path))
still('name', name(), 0, 68, 3.2)
g.save(OUT)


def picture(f, back):
    pv = Image.new('RGBA', (400, 240), back)
    for z, im, x, y, w, h, at in sorted(layers, key=lambda l: l[0]):
        if (p := at(f)) is not None:
            im = im.resize((max(1, round(w)), max(1, round(h))), Image.BILINEAR); o = round(200 + x + p[0]), round(120 + y + p[1])
            a = np.asarray(im)[..., 3]; ys, xs = np.nonzero(a > 60)
            cut = sum(not shown(o[0] + px - 200, o[1] + py - 120) for px, py in zip(xs, ys))
            assert not cut, f'the HOME Menu would cut {cut} pixels of a layer at depth {z:.1f}'
            pv.alpha_composite(im, (max(0, o[0]), max(0, o[1])))
    return pv.convert('RGB')


movie = [picture(f, (236, 238, 242)) for f in range(0, FRAMES, 6)]      # checks every part of the loop too
if len(sys.argv) > 3:
    movie[0].save(sys.argv[3], save_all=True, append_images=movie[1:], duration=100, loop=0)
