"""Draws src/glyphscape.ico: a mint @ glowing on a dark tile, with faint ASCII rows behind it.

    python tools/make_icon.py   (needs Pillow)
"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter, ImageFont

BG, BG2, BORDER, MINT = (13, 15, 19), (24, 28, 36), (42, 48, 60), (110, 240, 160)
FONTS = Path("C:/Windows/Fonts")
OUT = Path(__file__).resolve().parent.parent / "src" / "glyphscape.ico"


def tile(size):
    s = size * 4  # draw large, shrink for smooth edges
    img = Image.new("RGBA", (s, s))
    mask = Image.new("L", (s, s))
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, s - 1, s - 1), radius=s * 0.22, fill=255)

    grad = Image.new("RGBA", (s, s))
    gd = ImageDraw.Draw(grad)
    for y in range(s):
        k = y / s
        gd.line((0, y, s, y), fill=tuple(int(a + (b - a) * k) for a, b in zip(BG2, BG)) + (255,))
    img.paste(grad, (0, 0), mask)

    if size >= 48:  # faint rows of characters, brighter toward the middle, like the wallpaper
        f = ImageFont.truetype(str(FONTS / "consola.ttf"), int(s * 0.075))
        d = ImageDraw.Draw(img)
        ramp = " .:-=+*#%@"
        for row in range(11):
            y = s * (0.08 + row * 0.08)
            for col in range(14):
                x = s * (0.07 + col * 0.063)
                dx, dy = (x / s - 0.5), (y / s - 0.55)
                v = max(0.0, 1 - (dx * dx + dy * dy) ** 0.5 * 1.9)
                ch = ramp[int(v * (len(ramp) - 1))]
                d.text((x, y), ch, font=f, fill=MINT + (int(25 + 45 * v),))
        img.putalpha(Image.composite(img.getchannel("A"), mask, mask))

    font = ImageFont.truetype(str(FONTS / "consolab.ttf"), int(s * (0.78 if size > 24 else 0.92)))
    glyph = Image.new("RGBA", (s, s))
    gd = ImageDraw.Draw(glyph)
    box = gd.textbbox((0, 0), "@", font=font)
    pos = ((s - (box[2] - box[0])) / 2 - box[0], (s - (box[3] - box[1])) / 2 - box[1])
    gd.text(pos, "@", font=font, fill=MINT + (255,))
    glow = glyph.filter(ImageFilter.GaussianBlur(s * 0.06))
    glow.putalpha(glow.getchannel("A").point(lambda a: int(a * 0.9)))
    img.alpha_composite(glow)
    img.alpha_composite(glyph)

    if size >= 32:  # thin border so the tile reads on dark taskbars
        edge = Image.new("RGBA", (s, s))
        ImageDraw.Draw(edge).rounded_rectangle((1, 1, s - 2, s - 2), radius=s * 0.22, outline=BORDER + (255,), width=max(4, s // 64))
        img.alpha_composite(edge)
    return img.resize((size, size), Image.LANCZOS)


sizes = [16, 20, 24, 32, 48, 256]
images = [tile(n) for n in sizes]
images[-1].save(OUT, sizes=[(n, n) for n in sizes], append_images=images[:-1])
images[-1].save(OUT.with_suffix(".png"))
print("wrote", OUT)
