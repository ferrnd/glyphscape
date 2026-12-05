"""Draws src/glyphscape.ico: a rosette of seven overlapping neon circles drawn in ASCII on a black
terminal tile with scanlines. Overlaps mix their colours and get denser characters.
Small sizes show the rosette as pixels, since letters would blur.

    python tools/make_icon.py   (needs Pillow)
"""
import colorsys
import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

OUT = Path(__file__).resolve().parent.parent / "src" / "glyphscape.ico"
MONO = "C:/Windows/Fonts/lucon.ttf"  # Lucida Console, as in the app's terminal
PETALS = 7


def petals():
    """Centre, radius and colour of each circle (x, y in 0..1); hues go round the rainbow."""
    out = []
    for i in range(PETALS):
        a = -math.pi / 2 + i * 2 * math.pi / PETALS
        hue = (i / PETALS + 0.98) % 1
        r, g, b = colorsys.hsv_to_rgb(hue, 1.0, 1.0)
        out.append((0.5 + 0.2 * math.cos(a), 0.5 + 0.2 * math.sin(a), 0.205, (r, g, b)))
    return out


PETAL = petals()


def color_at(x, y):
    """Where circles overlap their colours mix, a little darker, like stacked transparent films."""
    acc, n = [0.0, 0.0, 0.0], 0
    for cx, cy, r, c in PETAL:
        if math.hypot(x - cx, y - cy) < r:
            n += 1
            for k in range(3):
                acc[k] += c[k]
    if not n:
        return (0, 0, 0), 0
    dim = 1 - 0.13 * (n - 1)
    return tuple(min(255, int(v / n * dim * 255)) for v in acc), n


def tile(size):
    s = size * 4  # draw large, shrink for smooth edges
    img = Image.new("RGBA", (s, s))
    mask = Image.new("L", (s, s))
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, s - 1, s - 1), radius=s * 0.18, fill=255)
    bg = Image.new("RGBA", (s, s), (6, 10, 8, 255))
    if size >= 48:  # scanlines
        d = ImageDraw.Draw(bg)
        for y in range(0, s, max(2, s // 64)):
            d.line((0, y, s, y), fill=(10, 22, 14, 255))
    img.paste(bg, (0, 0), mask)

    pad = s * 0.06
    area = s - 2 * pad
    if size >= 128:  # ASCII: a character per cell, picked by brightness, on a dim glow of its colour
        cells = 34
        cw = area / cells
        rows = round(area / (cw * 1.25))
        ch = area / rows
        font = ImageFont.truetype(MONO, max(6, int(ch * 1.08)))
        d = ImageDraw.Draw(img)
        for r in range(rows):
            for c in range(cells):
                col, n = color_at((c + 0.5) / cells, (r + 0.5) / rows)
                if not n:
                    continue
                x0, y0 = pad + c * cw, pad + r * ch
                d.rectangle((x0, y0, x0 + cw, y0 + ch), fill=tuple(int(v * 0.28) for v in col) + (255,))
                up = min(1.8, 255 / max(1, max(col)))
                glyph = " +x#%@@@"[n]  # denser where more circles overlap
                d.text((x0 + cw / 2, y0 + ch / 2), glyph, font=font, fill=tuple(min(255, int(v * up)) for v in col) + (255,), anchor="mm")
    else:  # pixels
        n = 64
        small = Image.new("RGBA", (n, n))
        for yy in range(n):
            for xx in range(n):
                col, k = color_at((xx + 0.5) / n, (yy + 0.5) / n)
                if k:
                    small.putpixel((xx, yy), tuple(min(255, int(v * 1.25)) for v in col) + (255,))
        small = small.resize((int(area), int(area)), Image.LANCZOS)
        img.alpha_composite(small, (int(pad), int(pad)))

    edge = Image.new("RGBA", (s, s))
    ImageDraw.Draw(edge).rounded_rectangle((1, 1, s - 2, s - 2), radius=s * 0.18, outline=(40, 120, 70, 255), width=max(4, s // 48))
    img.alpha_composite(edge)
    return img.resize((size, size), Image.LANCZOS)


sizes = [16, 20, 24, 32, 48, 256]
images = [tile(n) for n in sizes]
images[-1].save(OUT, sizes=[(n, n) for n in sizes], append_images=images[:-1])
images[-1].save(OUT.with_suffix(".png"))
print("wrote", OUT)
