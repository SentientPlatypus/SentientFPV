"""Procedural NYC shopfront fascia atlas: 2 columns x 16 rows of 8:1 signs."""
import os
import random

from PIL import Image, ImageDraw, ImageFont

from typology import SHOPS

W, H = 1024, 128
STYLES = [  # board, lettering, trim
    ((18, 54, 40), (236, 226, 196), (190, 160, 90)), ((122, 22, 24), (250, 244, 232), (230, 200, 120)),
    ((16, 34, 78), (240, 244, 250), (150, 180, 220)), ((14, 14, 16), (214, 178, 98), (214, 178, 98)),
    ((238, 232, 218), (30, 30, 34), (130, 40, 30)), ((214, 160, 24), (22, 20, 18), (22, 20, 18)),
    ((245, 245, 242), (176, 24, 30), (176, 24, 30)), ((52, 58, 64), (245, 245, 245), (120, 200, 190)),
]
FONTS = ["arialbd.ttf", "georgiab.ttf", "trebucbd.ttf", "impact.ttf", "timesbd.ttf", "verdanab.ttf", "segoeuib.ttf",
         "DejaVuSans-Bold.ttf"]


def font(name, size):
    for n in (name, "arialbd.ttf", "DejaVuSans-Bold.ttf"):
        try:
            return ImageFont.truetype(n, size)
        except OSError:
            continue
    return ImageFont.load_default()


def build(path):
    rng = random.Random(1853)
    atlas = Image.new("RGB", (2 * W, 16 * H), (20, 20, 20))
    for i, text in enumerate(SHOPS):
        board, ink, trim = STYLES[rng.randrange(len(STYLES))] if i < 31 else ((24, 92, 58), (255, 255, 255), (255, 255, 255))
        im = Image.new("RGB", (W, H), board)
        d = ImageDraw.Draw(im)
        d.rectangle((10, 10, W - 11, H - 11), outline=trim, width=4)
        face = FONTS[rng.randrange(len(FONTS) - 1)]
        size = 76
        while size > 20:
            f = font(face, size)
            box = d.textbbox((0, 0), text, font=f)
            if box[2] - box[0] <= W - 110:
                break
            size -= 3
        d.text(((W - (box[2] - box[0])) / 2 - box[0], (H - (box[3] - box[1])) / 2 - box[1]), text, font=f, fill=ink)
        atlas.paste(im, ((i % 2) * W, (i // 2) * H))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    atlas.save(path)


def uv(i):
    """(u0, v0, u1, v1) of sign i, v down."""
    u0, v0 = (i % 2) * 0.5, (i // 2) / 16.0
    return u0 + 0.004, v0 + 0.003, u0 + 0.496, v0 + 1 / 16.0 - 0.003
