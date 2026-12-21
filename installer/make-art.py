"""Makes the installer's wizard pictures from the artwork in assets/.

Run from the repo root:  python installer/make-art.py
Writes installer/art/wizard-*.bmp and wizard-small-*.bmp (Inno Setup wants BMPs).
"""
import os
from PIL import Image, ImageDraw, ImageFont, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "installer", "art")
os.makedirs(OUT, exist_ok=True)

GOLD = (232, 168, 32)
GOLD_DARK = (150, 100, 16)
BLUE = (28, 40, 120)
INK = (20, 12, 6)

wall = Image.open(os.path.join(ROOT, "assets", "wallpaper.jpg")).convert("RGB")
title_font = os.path.join(ROOT, "assets", "Dune2k.ttf")


def stripes(img, thickness, side="both"):
    """The game's gold and blue striped frame, down the sides of the picture."""
    w, h = img.size
    d = ImageDraw.Draw(img)
    for x0 in ([0] if side == "left" else [0, w - thickness]):
        d.rectangle([x0, 0, x0 + thickness - 1, h], fill=GOLD_DARK)
        step = thickness * 2
        for y in range(-thickness * 2, h + thickness * 2, step):
            d.polygon([(x0, y), (x0 + thickness, y - thickness),
                       (x0 + thickness, y - thickness + step // 2),
                       (x0, y + step // 2)], fill=BLUE)
    return img


def glow_text(img, xy, text, font, fill):
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.text((xy[0] + 3, xy[1] + 3), text, font=font, fill=(0, 0, 0, 230))
    layer = layer.filter(ImageFilter.GaussianBlur(2))
    d = ImageDraw.Draw(layer)
    d.text(xy, text, font=font, fill=fill + (255,))
    img.paste(layer, (0, 0), layer)


def big(width, height):
    """The tall picture on the welcome and finish pages."""
    scale = height / 314.0
    # The trooper and the domes, cropped to the picture's shape.
    ch = wall.height
    cw = int(ch * width / height)
    x0 = int(430 * 3.11)
    pic = wall.crop((x0, 0, x0 + cw, ch)).resize((width, height), Image.LANCZOS)

    # Darken the top and bottom so that the lettering reads.
    shade = Image.new("L", (width, height), 0)
    sd = ImageDraw.Draw(shade)
    for y in range(height):
        t = y / height
        a = int(200 * max(0.0, 1 - t / 0.30) + 220 * max(0.0, (t - 0.70) / 0.30))
        sd.line([(0, y), (width, y)], fill=min(a, 235))
    pic.paste(Image.new("RGB", (width, height), INK), (0, 0), shade)

    stripes(pic, max(4, round(6 * scale)))
    f1 = ImageFont.truetype(title_font, round(30 * scale))
    f2 = ImageFont.truetype(title_font, round(17 * scale))
    for text, font, y in (("DUNE", f1, 14), ("DYNASTY", f1, 40)):
        w = ImageDraw.Draw(pic).textlength(text, font=font)
        glow_text(pic, ((width - w) / 2, round(y * scale)), text, font, GOLD)
    for text, y in (("REPLICA", 262), ("EDITION", 284)):
        w = ImageDraw.Draw(pic).textlength(text, font=f2)
        glow_text(pic, ((width - w) / 2, round(y * scale)), text, f2, (240, 214, 150))
    return pic


def small(size):
    """The square in the corner of the other pages: the trooper's helmet."""
    # Coordinates are from the wallpaper shown 2576 px wide (it is 8000 px wide: 3.11 times).
    cx, cy = int(970 * 3.11), int(640 * 3.11)
    half = int(210 * 3.11)
    pic = wall.crop((cx - half, cy - half, cx + half, cy + half)).resize((size, size), Image.LANCZOS)
    d = ImageDraw.Draw(pic)
    b = max(2, size // 22)
    d.rectangle([0, 0, size - 1, size - 1], outline=GOLD, width=b)
    d.rectangle([b, b, size - 1 - b, size - 1 - b], outline=BLUE, width=max(1, b // 2))
    return pic


for w, h in ((164, 314), (192, 365), (246, 459), (328, 628)):
    big(w, h).save(os.path.join(OUT, "wizard-%d.bmp" % w))
for s in (55, 64, 83, 110):
    small(s).save(os.path.join(OUT, "wizard-small-%d.bmp" % s))
print("art written to", OUT)
