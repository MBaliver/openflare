#!/usr/bin/env python3
"""3ds-banner.py PARTS OUT.glb [PREVIEW.gif]: the HOME Menu's banner as a scene, for 3ds-cgfx.py.

The two heroes of ShadowFlare's character screen with OpenFlare's lettering before them: layers that always face the viewer, with the
3D slider's depth between them, and sparks that rise around them. PARTS/male.png and PARTS/female.png are the pictures of
the player's own copy, as sfview --sheet writes them (3ds-cia.sh). Needs Pillow, numpy and rsvg-convert."""
import io, json, math, random, re, struct, subprocess, sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

parts, OUT, root = Path(sys.argv[1]), sys.argv[2], Path(__file__).resolve().parent.parent
CAM_Z, CAM_Y, TAN = 44.786, 1.0, math.tan(math.radians(15))    # the menu's camera
FRAMES = 240            # the loop, at 60 a second
K = 4                   # drawn this many times as large


def unit(z): return (CAM_Z - z) * TAN / 120      # a pixel of the upper screen, at that depth


def shown(x, y):        # the menu cuts a banner outside of an ellipse, and in a line under its bar (measured on a New 2DS XL, a margin kept)
    return (x / 200) ** 2 + (y / 106) ** 2 < 1 and y > -87


def four(im):           # RGBA4, the menu's format for soft edges: spread the error instead of stripes
    a = np.asarray(im.convert('RGBA')).astype(float)
    bayer = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) / 16 - 15 / 32
    t = np.tile(bayer, (a.shape[0] // 4 + 1, a.shape[1] // 4 + 1))[:a.shape[0], :a.shape[1], None]
    b = np.clip(np.round(a / 17 + t * (a > 0) * (a < 255)), 0, 15) * 17
    return Image.fromarray(b.astype('uint8'), 'RGBA')


def hard(im):           # RGBA5551: a pixel is there or not
    im.putalpha(im.getchannel('A').point(lambda a: 255 if a >= 128 else 0)); return im.crop(im.getbbox())


def hero(name, rows, scale):    # the first rows of a figure, smaller, with a dark line around it for any theme
    a = np.array(Image.open(parts / f'{name}.png').convert('RGB')); there = ~(a == (48, 48, 64)).all(2)     # sfview's own ground
    im = Image.fromarray(np.dstack([a, there * 255]).astype('uint8'), 'RGBA'); im = im.crop(im.getbbox()); im = im.crop((0, 0, im.width, rows))
    im = im.convert('RGBa').resize((round(im.width * scale), round(im.height * scale)), Image.LANCZOS).convert('RGBA').filter(ImageFilter.UnsharpMask(.8, 60, 2))
    b = Image.new('RGBA', (im.width + 6, im.height + 3)); b.paste(im, (3, 3)); m = b.getchannel('A').point(lambda v: 255 if v > 110 else 0)
    out = Image.new('RGBA', b.size); out.paste((14, 9, 8, 255), (0, 0), m.filter(ImageFilter.GaussianBlur(1.6)).point(lambda v: 255 if v > 28 else 0))
    out.alpha_composite(b); return hard(out)


def name(w):
    svg = re.search(r'<svg class="word".*?</svg>', (root / 'site/index.html').read_text(), re.S).group(0)
    svg = svg.replace('<svg class="word"', '<svg xmlns="http://www.w3.org/2000/svg" fill="#fff"')
    word = Image.open(io.BytesIO(subprocess.run(['rsvg-convert', '-w', str(w * K)], input=svg.encode(), stdout=subprocess.PIPE, check=True).stdout)).getchannel('A')
    m = Image.new('L', (word.width + 12 * K, word.height + 12 * K)); m.paste(word, (6 * K, 6 * K)); face = Image.new('RGB', m.size)
    for y in range(m.height):
        t = y / m.height; ImageDraw.Draw(face).line([(0, y), (m.width, y)], fill=tuple(round(p + (q - p) * t) for p, q in zip((255, 240, 190), (222, 164, 84))))
    im = Image.new('RGBA', m.size); im.paste((16, 9, 6, 255), (0, 0), m.filter(ImageFilter.GaussianBlur(2.2 * K)).point(lambda v: min(255, v * 9)))
    im.paste(face, (0, 0), m); return hard(im.resize((m.width // K, m.height // K), Image.LANCZOS))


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


def quad(ident, mat, uv, im, x, y, w, z):  # its middle at x, y pixels from the screen's, w pixels wide
    u, h = unit(z), w * im.height / im.width
    l, r, t, b = (x - w / 2) * u, (x + w / 2) * u, CAM_Y - (y - h / 2) * u, CAM_Y - (y + h / 2) * u
    m = g.mesh([(l, b, z), (r, b, z), (r, t, z), (l, t, z)], [(0., 0., 1.)] * 4, [(uv[0], uv[3]), (uv[2], uv[3]), (uv[2], uv[1]), (uv[0], uv[1])], [0, 1, 2, 0, 2, 3], mat, name=ident)
    return g.node(ident, m), h


def still(ident, im, x, y, z):  # a slow drift of a pixel or two looks like a low frame rate there: only the sparks move
    mat, uv = sheet(ident, [im], 'MASK'); node, h = quad(ident, mat, uv[0], im, x, y, im.width, z)
    layers.append((z, im, x - im.width / 2, y - h / 2, im.width, h, lambda f: (0, 0)))


AWAY = 400.0        # where a spark waits
still('male', hero('male', 190, .76), -44, -10, -1.6)
still('female', hero('female', 184, .76), 41, -10, .8)
spark = Image.new('RGBA', (12, 12)); r = np.hypot(*(np.mgrid[0:12, 0:12] - 5.5)) / 6
spark = Image.fromarray(np.dstack([np.full_like(r, 255), (250 - 150 * r).clip(0, 255), (190 - 230 * r).clip(0, 255), (330 * (1 - r)).clip(0, 255)]).astype('uint8'), 'RGBA')
smat, suv = sheet('spark', [four(spark)], 'BLEND'); rnd = random.Random(5)
for i in range(30):
    x, y, z, size, late, tall, sway = rnd.choice((-1, 1)) * rnd.uniform(4, 112), rnd.uniform(24, 46), (-2.6, 2.)[i % 3 > 0], rnd.uniform(3.5, 8), round(i * FRAMES / 30), rnd.uniform(80, 116), rnd.uniform(4, 10)
    node, h = quad(f'spark{i}', smat, suv[0], spark, x, y, size, z); u = unit(z); life = 128

    def path(f, x=x, late=late, tall=tall, sway=sway, i=i):
        a = (f - late) % FRAMES
        if a >= life: return None
        t = a / life
        return sway * math.sin(t * 7 + i), -tall * t
    keys = sorted({0, FRAMES} | {(late + a) % FRAMES for a in [*range(0, life, 4), life - 1, life, FRAMES - 1]})
    at = [path(f) for f in keys]
    g.anim_translation('COMMON', node, [f / 60 for f in keys], [(p[0] * u, -p[1] * u, 0.) if p else (0., AWAY, 0.) for p in at])
    layers.append((z, spark, x - size / 2, y - h / 2, size, h, path))
still('name', name(226), 0, 61, 3.2)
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
