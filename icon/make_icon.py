# SteamNX icon: original art (fanned game cards with a download arrow,
# two simple controller halves at the sides).
# No Valve, Steam or Nintendo logos or artwork. Run: python3 -I make_icon.py out.jpg
import sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont
S = 1024
def lerp(a, b, t): return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))
img = Image.new("RGB", (S, S))
top, bot = (12, 20, 38), (18, 62, 112)
px = img.load()
for y in range(S):
    for x in range(S):
        t = min(1, max(0, (y * 0.75 + x * 0.25) / S))
        px[x, y] = lerp(top, bot, t)
glow = Image.new("L", (S, S), 0)
ImageDraw.Draw(glow).ellipse((180, 120, 860, 760), fill=150)
glow = glow.filter(ImageFilter.GaussianBlur(120))
img = Image.composite(Image.new("RGB", (S, S), (26, 159, 255)), img, glow.point(lambda v: v * 0.55))

def card(angle, dx, dy, fill, outline):
    layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    w, h = 300, 430
    x0, y0 = (S - w) // 2, 170
    d.rounded_rectangle((x0, y0, x0 + w, y0 + h), radius=46, fill=fill, outline=outline, width=10)
    layer = layer.rotate(angle, resample=Image.BICUBIC, center=(S // 2, 600))
    shadow = layer.split()[3].filter(ImageFilter.GaussianBlur(24)).point(lambda v: v * 0.55)
    out = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    out.paste((0, 0, 0, 255), (dx + 10, dy + 24), shadow)
    out.alpha_composite(layer, (dx, dy))
    return out

base = img.convert("RGBA")
base.alpha_composite(card(12, 46, 10, (44, 58, 96, 255), (90, 110, 160, 255)))
base.alpha_composite(card(-12, -46, 10, (44, 58, 96, 255), (90, 110, 160, 255)))
front = card(0, 0, 0, (236, 240, 248, 255), (255, 255, 255, 255))
base.alpha_composite(front)
d = ImageDraw.Draw(base)
# download arrow on the front card
cx, ay = S // 2, 250
d.rounded_rectangle((cx - 36, ay, cx + 36, ay + 160), radius=18, fill=(26, 159, 255))
d.polygon([(cx - 110, ay + 125), (cx + 110, ay + 125), (cx, ay + 255)], fill=(26, 159, 255))
d.rounded_rectangle((cx - 110, ay + 285, cx + 110, ay + 317), radius=16, fill=(26, 159, 255))

def half(x0, left, color):
    """A plain controller half: a rounded grip, a stick and four buttons."""
    layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    g = ImageDraw.Draw(layer)
    w, h, y0 = 150, 470, 170
    g.rounded_rectangle((x0, y0, x0 + w, y0 + h), radius=70, fill=color)
    # the side facing the cards is straighter
    if left: g.rounded_rectangle((x0 + w - 60, y0, x0 + w, y0 + h), radius=22, fill=color)
    else: g.rounded_rectangle((x0, y0, x0 + 60, y0 + h), radius=22, fill=color)
    dark = (16, 22, 36, 255)
    sx, sy = x0 + w // 2, y0 + (130 if left else 300)
    g.ellipse((sx - 40, sy - 40, sx + 40, sy + 40), fill=dark)
    g.ellipse((sx - 26, sy - 26, sx + 26, sy + 26), fill=(60, 70, 96, 255))
    bx, by = x0 + w // 2, y0 + (300 if left else 130)
    for dx, dy in ((0, -36), (0, 36), (-36, 0), (36, 0)):
        g.ellipse((bx + dx - 15, by + dy - 15, bx + dx + 15, by + dy + 15), fill=dark)
    sh = layer.split()[3].filter(ImageFilter.GaussianBlur(20)).point(lambda v: v * 0.5)
    base.paste((0, 0, 0, 255), (8, 20), sh)
    base.alpha_composite(layer)

half(78, True, (26, 159, 255, 255))
half(S - 78 - 150, False, (124, 96, 236, 255))
# wordmark
font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 150)
text = "SteamNX"
tw = d.textlength(text, font=font)
d.text(((S - tw) / 2 + 4, 742 + 6), text, font=font, fill=(0, 0, 0, 120))
d.text(((S - tw) / 2, 742), text, font=font, fill=(255, 255, 255))
out = base.convert("RGB").resize((256, 256), Image.LANCZOS)
out.save(sys.argv[1], "JPEG", quality=92, subsampling=0)
base.convert("RGB").resize((512, 512), Image.LANCZOS).save(sys.argv[1].replace(".jpg", "-preview.png"))
