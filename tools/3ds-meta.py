#!/usr/bin/env python3
"""3ds-meta.py GAMEDIR OUTDIR: the HOME Menu's icon and banner, with their sound, made from the player's own copy of the game.

The icon is the one inside ShadowFlare.exe, the sound is Remote Town's music (BGM00.Voc), the name is OpenFlare's lettering
(site/index.html). Nothing of it is kept in the repository. Needs Pillow and rsvg-convert."""
import io, re, struct, subprocess, sys, wave
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

game, out, root = Path(sys.argv[1]), Path(sys.argv[2]), Path(__file__).resolve().parent.parent


def exe_icon(path, side=32, bits=8):
    d = path.read_bytes()
    pe = struct.unpack_from('<I', d, 60)[0]
    nsec, opt = struct.unpack_from('<H', d, pe + 6)[0], struct.unpack_from('<H', d, pe + 20)[0]
    secs = [struct.unpack_from('<8sIIII', d, pe + 24 + opt + 40 * i) for i in range(nsec)]
    def off(rva):
        return next(rva - va + ro for _, vs, va, rs, ro in secs if va <= rva < va + max(vs, rs))
    base = off(struct.unpack_from('<I', d, pe + 24 + 96 + 16)[0])
    def walk(at, path=()):
        named, ids = struct.unpack_from('<HH', d, base + at + 12)
        for i in range(named + ids):
            key, val = struct.unpack_from('<II', d, base + at + 16 + 8 * i)
            if val >> 31:
                yield from walk(val & 0x7fffffff, path + (key,))
            else:
                rva, size = struct.unpack_from('<II', d, base + val)
                yield path + (key,), d[off(rva):off(rva) + size]
    res = list(walk(0))
    pics = {p[1]: b for p, b in res if p[0] == 3}
    for p, b in res:
        if p[0] != 14:
            continue
        for i in range(struct.unpack_from('<H', b, 4)[0]):
            w, h, c, z, pl, bpp, size, n = struct.unpack_from('<BBBBHHIH', b, 6 + 14 * i)
            if (w, bpp) == (side, bits):
                head = struct.pack('<HHHBBBBHHII', 0, 1, 1, w, h, c, z, pl, bpp, size, 22)
                return Image.open(io.BytesIO(head + pics[n])).convert('RGBA')
    sys.exit('no icon of that size in ' + str(path))


def night(w, h):  # the title's dark blue, lighter in the middle
    im = Image.new('RGB', (w, h))
    for y in range(h):
        for x in range(w):
            t = max(0, 1 - ((x / w - .5) ** 2 + (y / h - .45) ** 2) * 3.2)
            im.putpixel((x, y), (int(8 + 16 * t), int(12 + 34 * t), int(24 + 66 * t)))
    return im


lily = exe_icon(game / 'ShadowFlare.exe')
icon = night(48, 48)
ImageDraw.Draw(icon).rectangle((0, 0, 47, 47), outline=(92, 78, 46))
ImageDraw.Draw(icon).rectangle((1, 1, 46, 46), outline=(24, 20, 14))
icon.paste(lily, (8, 8), lily)
icon.save(out / 'icon.png')

svg = re.search(r'<svg class="word".*?</svg>', (root / 'site/index.html').read_text(), re.S).group(0)
svg = svg.replace('<svg class="word"', '<svg xmlns="http://www.w3.org/2000/svg" fill="#f4d991"')
word = Image.open(io.BytesIO(subprocess.run(['rsvg-convert', '-w', '150'], input=svg.encode(), stdout=subprocess.PIPE, check=True).stdout)).convert('RGBA')
banner = Image.new('RGBA', (256, 128))  # the menu shows an ellipse of about 211 x 113 of it
big = lily.resize((64, 64), Image.NEAREST)
banner.alpha_composite(big, (96, 4))
edge = Image.new('RGBA', banner.size)
edge.alpha_composite(word, ((256 - word.width) // 2, 65))
dark = Image.new('RGBA', banner.size, (26, 18, 4, 255))
dark.putalpha(edge.getchannel('A').filter(ImageFilter.MaxFilter(5)))
banner.alpha_composite(dark)
banner.alpha_composite(edge)
assert all(((x - 127.5) / 105.5) ** 2 + ((y - 63.5) / 56.5) ** 2 <= 1 for y in range(128) for x in range(256) if banner.getpixel((x, y))[3] > 128), 'cut by the menu'
banner.save(out / 'banner.png')

voc = (game / 'System/Game/Music/BGM00.Voc').read_bytes()
fmt, ch, rate, _, _, bits, _, size = struct.unpack_from('<HHIIHHHI', voc, 24 + 4 + 512)
pcm = voc[24 + 4 + 512 + 22:][:size]
assert voc[:9] == b'VoiceData' and fmt == 1
with wave.open(str(out / 'town.wav'), 'wb') as w:
    w.setnchannels(ch); w.setsampwidth(bits // 8); w.setframerate(rate); w.writeframes(pcm)
# 2.9 s in stereo at 32 kHz plays there; 3 s, or one channel, stays silent
subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', out / 'town.wav', '-t', '2.9', '-ac', '2', '-ar', '32000',
                '-af', 'afade=t=out:st=1.2:d=1.65', '-c:a', 'pcm_s16le', out / 'banner.wav'], check=True)
