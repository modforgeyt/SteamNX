"""Desktop preview only: makes simple, original placeholder cover art (colour
gradients, shapes and the game's name) so the screenshots show a grid of
covers. These are not Steam's covers; the real app downloads those."""
import os, random, sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont

FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
GAMES = {  # app: (name, kind) - p portrait, h header, none = no art
    400: ("Portal", "p"), 504230: ("Celeste", "p"), 367520: ("Hollow Knight", "p"),
    413150: ("Stardew Valley", "p"), 105600: ("Terraria", "p"), 70: ("Half-Life", "p"),
    220: ("Half-Life 2", "h"), 2200: ("Quake III Arena", "p"), 1145360: ("Hades", "p"),
    440: ("Team Fortress 2", "h"), 588650: ("Dead Cells", "p"), 590380: ("Into the Breach", "p"),
    646570: ("Slay the Spire", "p"), 2280: ("DOOM (1993)", "p"), 620: ("Portal 2", "p"),
    268910: ("Cuphead", "p"), 427520: ("Factorio", "p"), 391540: ("Undertale", "p"),
}

def wrap(draw, text, font, width):
    words, lines, cur = text.split(), [], ""
    for w in words:
        t = (cur + " " + w).strip()
        if draw.textlength(t, font=font) <= width or not cur:
            cur = t
        else:
            lines.append(cur); cur = w
    return lines + [cur]

def art(app, name, w, h):
    rnd = random.Random(app)
    hue = [rnd.randint(40, 230) for _ in range(3)]
    other = [rnd.randint(10, 120) for _ in range(3)]
    img = Image.new("RGB", (w, h))
    px = img.load()
    for y in range(h):
        k = y / h
        c = tuple(int(hue[i] * (1 - k) + other[i] * k) for i in range(3))
        for x in range(w):
            px[x, y] = c
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    for _ in range(9):
        r = rnd.randint(w // 10, w // 2)
        x, y = rnd.randint(-r, w), rnd.randint(-r, h)
        col = tuple(rnd.randint(0, 255) for _ in range(3)) + (rnd.randint(40, 110),)
        if rnd.random() < 0.5:
            d.ellipse((x, y, x + r, y + r), fill=col)
        else:
            d.polygon([(x, y), (x + r, y + rnd.randint(-r, r)), (x + rnd.randint(-r, r), y + r)], fill=col)
    layer = layer.filter(ImageFilter.GaussianBlur(w // 60 + 1))
    img = Image.alpha_composite(img.convert("RGBA"), layer)
    d = ImageDraw.Draw(img)
    size = w // 9 if h > w else h // 6
    font = ImageFont.truetype(FONT, size)
    lines = wrap(d, name.upper(), font, w * 0.84)
    y = h * (0.66 if h > w else 0.5) - len(lines) * size * 0.6
    for line in lines:
        tw = d.textlength(line, font=font)
        d.text(((w - tw) / 2 + 3, y + 3), line, font=font, fill=(0, 0, 0, 140))
        d.text(((w - tw) / 2, y), line, font=font, fill=(255, 255, 255, 255))
        y += size * 1.2
    return img.convert("RGB")

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
for app, (name, kind) in GAMES.items():
    w, h = (600, 900) if kind == "p" else (460, 215)
    art(app, name, w, h).save(os.path.join(out, f"{app}-{kind}"), "JPEG", quality=88)
