"""Draws src/glyphscape.ico in the Windows XP style: a small monitor whose screen shows a
sunset over mountains drawn in coloured characters, the way the app draws a wallpaper.

    python tools/make_icon.py   (needs Pillow)
"""
import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

OUT = Path(__file__).resolve().parent.parent / "src" / "glyphscape.ico"
MONO = "C:/Windows/Fonts/lucon.ttf"  # Lucida Console, as in the app's terminal


def lerp(a, b, t):
    return tuple(int(x + (y - x) * t) for x, y in zip(a, b))


def color_at(x, y):
    """The picture behind the characters: a sunset over two mountain ridges (x, y in 0..1)."""
    far = 0.58 - 0.10 * math.sin(x * 6.0 + 0.5) - 0.05 * math.sin(x * 15.0 + 1.0)
    near = 0.74 - 0.08 * math.sin(x * 4.0 + 2.2) - 0.04 * math.sin(x * 11.0)
    if y > near:
        return lerp((70, 45, 110), (30, 20, 60), (y - near) / (1 - near))
    if y > far:
        return lerp((150, 80, 150), (95, 55, 125), (y - far) / max(0.01, near - far))
    d = math.hypot((x - 0.64) * 1.4, y - 0.42)
    if d < 0.17:
        return lerp((255, 245, 190), (255, 200, 110), d / 0.17)
    sky = lerp((40, 30, 100), (225, 95, 125), y / 0.45) if y < 0.45 else lerp((225, 95, 125), (255, 185, 105), (y - 0.45) / 0.15)
    glow = max(0.0, 1 - d / 0.45) ** 2
    return lerp(sky, (255, 215, 140), glow * 0.6)


RAMP = " .:-=+*xoX#%@"


def scene(w, h, cells):
    """The screen as the app would draw it: characters picked by brightness, each on a darker glow
    of its own colour. Below 10 cells the picture itself is shown, as pixels would blur letters."""
    if cells < 10:
        small = Image.new("RGB", (cells * 2, int(cells * 2 * h / w)))
        for yy in range(small.height):
            for xx in range(small.width):
                small.putpixel((xx, yy), color_at((xx + 0.5) / small.width, (yy + 0.5) / small.height))
        return small.resize((w, h), Image.LANCZOS)
    img = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(img)
    cw = w / cells
    rows = max(3, round(h / (cw * 1.3)))
    ch = h / rows
    font = ImageFont.truetype(MONO, max(6, int(ch * 1.1)))
    for r in range(rows):
        for c in range(cells):
            col = color_at((c + 0.5) / cells, (r + 0.5) / rows)
            lum = (299 * col[0] + 587 * col[1] + 114 * col[2]) / 255000
            box = (c * cw, r * ch, (c + 1) * cw, (r + 1) * ch)
            d.rectangle(box, fill=lerp((0, 0, 0), col, 0.5))
            up = min(1.6, 255 / max(col))
            d.text(((box[0] + box[2]) / 2, (box[1] + box[3]) / 2), RAMP[min(len(RAMP) - 1, int(lum * len(RAMP)))],
                   font=font, fill=tuple(min(255, int(v * up)) for v in col), anchor="mm")
    return img


def tile(size):
    s = size * 4  # draw large, shrink for smooth edges
    img = Image.new("RGBA", (s, s))
    d = ImageDraw.Draw(img)
    u = s / 64
    small = size <= 24

    # bezel: glossy grey, like the XP monitor icons, with a dark outline
    bezel = (2 * u, 6 * u, 62 * u, 50 * u) if not small else (1 * u, 4 * u, 63 * u, 56 * u)
    grad = Image.new("RGBA", (s, s))
    gd = ImageDraw.Draw(grad)
    for y in range(int(bezel[1]), int(bezel[3]) + 1):
        t = (y - bezel[1]) / (bezel[3] - bezel[1])
        gd.line((0, y, s, y), fill=lerp((140, 140, 140), (40, 40, 40), t) + (255,))
    mask = Image.new("L", (s, s))
    ImageDraw.Draw(mask).rounded_rectangle(bezel, radius=5 * u, fill=255)
    img.paste(grad, (0, 0), mask)
    d.rounded_rectangle(bezel, radius=5 * u, outline=(10, 10, 10, 255), width=max(2, int(1.6 * u)))

    # screen with the ASCII landscape
    pad = 5 * u if not small else 4.5 * u
    scr = (int(bezel[0] + pad), int(bezel[1] + pad), int(bezel[2] - pad), int(bezel[3] - pad))
    cells = 30 if size >= 128 else 8 if size >= 32 else 6
    img.paste(scene(scr[2] - scr[0], scr[3] - scr[1], cells), scr[:2])
    d.rectangle(scr, outline=(0, 0, 0, 255), width=max(2, int(1.2 * u)))
    # a soft gloss across the top half of the screen
    gloss = Image.new("RGBA", (s, s))
    ImageDraw.Draw(gloss).polygon([(scr[0], scr[1]), (scr[2], scr[1]), (scr[2], scr[1] + (scr[3] - scr[1]) * 0.35),
                                   (scr[0], scr[1] + (scr[3] - scr[1]) * 0.55)], fill=(255, 255, 255, 28))
    img.alpha_composite(gloss)

    if not small:  # stand
        d.polygon([(26 * u, 50 * u), (38 * u, 50 * u), (41 * u, 57 * u), (23 * u, 57 * u)], fill=(70, 70, 70, 255), outline=(10, 10, 10, 255))
        d.rounded_rectangle((16 * u, 56 * u, 48 * u, 61 * u), radius=2 * u, fill=(100, 100, 100, 255), outline=(10, 10, 10, 255), width=max(2, int(1.2 * u)))
    return img.resize((size, size), Image.LANCZOS)


sizes = [16, 20, 24, 32, 48, 256]
images = [tile(n) for n in sizes]
images[-1].save(OUT, sizes=[(n, n) for n in sizes], append_images=images[:-1])
images[-1].save(OUT.with_suffix(".png"))
print("wrote", OUT)
